/*
 * SPDX-License-Identifier: MIT
 */

#include "count_step.h"

#include <algorithm>
#include <bit>

#include "mark_order.h"

namespace bitoscope::trigger_row::words {

namespace {

constexpr uint64_t kLongerThanAnyCapture = uint64_t{1} << 63;

unsigned numberOf(Word marks) { return static_cast<unsigned>(std::popcount(marks)); }

Word withPlacesAfter(Word marks, uint64_t places) {
  if (places >= 63) return marks == 0 ? 0 : ~beforeFirst(marks);
  for (unsigned have = 0; have < places;) {
    const unsigned more = (std::min)(have + 1, static_cast<unsigned>(places) - have);
    marks |= marks << more;
    have += more;
  }
  return marks;
}

std::variant<NextEvents, EventDelay> eventsLater(uint64_t events) {
  if (events <= NextEvents::kMostEvents) return NextEvents(events);
  return EventDelay(events);
}

}

Word NextEvents::step(Word marks, Word event, Word breaks, Word* evenIfBroken) {
  if (evenIfBroken != nullptr) *evenIfBroken = 0;
  if ((event | breaks) == 0) return 0;
  if (evenIfBroken == nullptr) return afterAll(marks, event, breaks, carries_);
  Carries ifNothingBroke = carries_;
  const Word unbroken = afterAll(marks, event, breaks, carries_);
  *evenIfBroken = breaks == 0 ? unbroken : afterAll(marks, event, 0, ifNothingBroke);
  return unbroken;
}

Word NextEvents::afterAll(Word marks, Word event, Word breaks, Carries& carries) const {
  const Word gaps = ~(event | breaks);
  for (size_t i = 0; i < events_; ++i) {
    const Word unbroken = marks & ~breaks;
    const Word intoGaps = (unbroken << 1) | carries[i];
    const Word sum = gaps + intoGaps;
    carries[i] = (unbroken >> 63) | (sum < intoGaps ? 1 : 0);
    marks = event & sum;
  }
  return marks;
}

uint64_t NextEvents::waiting() const {
  uint64_t waiting = 0;
  for (size_t i = 0; i < events_; ++i) waiting += carries_[i];
  return waiting;
}

Word EventDelay::step(Word marks, Word event, Word breaks, Word* evenIfBroken) {
  if (evenIfBroken != nullptr) *evenIfBroken = 0;
  const bool nothingWaits = marks == 0 && waiting_ == 0;
  if (nothingWaits) return 0;
  const Word unbroken = event == 0 ? 0 : stepOverEvents(marks, event, breaks, evenIfBroken);
  const bool brokenSinceLastEvent = (breaks & fromLast(event)) != 0;
  if (brokenSinceLastEvent) forget();
  return unbroken;
}

Word EventDelay::stepOverEvents(Word marks, Word event, Word breaks, Word* evenIfBroken) {
  const unsigned events = numberOf(event);
  const Word begun = inOrderOf(event, marks);
  const Word broken = inOrderOf(event, Waiting().step(breaks, event));
  add(now_ + delay_, begun);
  const Word due = takeDue(events);
  if (broken != 0) {
    forget();
    const Word dueInThisWord = events > delay_ ? below(events - static_cast<unsigned>(delay_)) : 0;
    add(now_ + delay_, begun & fromLast(broken) & ~dueInThisWord);
  }
  now_ += events;
  if (evenIfBroken != nullptr) *evenIfBroken = onEvents(event, due);
  return onEvents(event, due & ~withPlacesAfter(broken, delay_ - 1));
}

void EventDelay::forget() {
  due_.clear();
  waiting_ = 0;
}

void EventDelay::add(uint64_t dueAt, Word marks) {
  waiting_ += numberOf(marks);
  const auto addToGroup = [this](uint64_t group, Word marksOfGroup) {
    if (marksOfGroup == 0) return;
    if (!due_.empty() && due_.back().firstEvent == group * 64) {
      due_.back().marks |= marksOfGroup;
    } else {
      due_.push_back({group * 64, marksOfGroup});
    }
  };
  const unsigned inGroup = dueAt % 64;
  addToGroup(dueAt / 64, marks << inGroup);
  addToGroup(dueAt / 64 + 1, inGroup == 0 ? 0 : marks >> (64 - inGroup));
}

Word EventDelay::takeDue(unsigned events) {
  const uint64_t end = now_ + events;
  Word due = 0;
  while (!due_.empty() && due_.front().firstEvent < end) {
    const Group& next = due_.front();
    due |= next.firstEvent >= now_ ? next.marks << (next.firstEvent - now_) : next.marks >> (now_ - next.firstEvent);
    if (next.firstEvent + 64 > end) break;
    due_.pop_front();
  }
  due &= below(events);
  waiting_ -= numberOf(due);
  return due;
}

StartTimes::StartTimes(uint64_t samples) : samples_((std::min)(samples, kLongerThanAnyCapture)) {}

void StartTimes::add(uint64_t base, Words starts, Words event, Words items, bool openBefore) {
  BlockWords paired;
  bool nextIsEvent = false;
  for (size_t i = starts.size(); i-- > 0;) {
    paired[i] = starts[i] & (whereNextIs(event[i], items[i]) | (nextIsEvent ? fromLast(items[i]) : 0));
    if (items[i] != 0) nextIsEvent = (event[i] & items[i] & (0 - items[i])) != 0;
  }
  if (openBefore && nextIsEvent) push(lastStart_ - lastStart_ % 64, Word{1} << (lastStart_ % 64));
  for (size_t i = 0; i < starts.size(); ++i) {
    push(base + i * 64, paired[i]);
    if (starts[i] != 0) lastStart_ = base + i * 64 + 63 - static_cast<unsigned>(std::countl_zero(starts[i]));
  }
}

void StartTimes::push(uint64_t base, Word marks) {
  if (marks == 0) return;
  if (!starts_.empty() && starts_.back().base == base) {
    starts_.back().marks |= marks;
  } else {
    starts_.push_back({base, marks});
  }
}

Word StartTimes::takeReachedLimits(uint64_t now) {
  Word reached = 0;
  while (!starts_.empty() && starts_.front().base + samples_ < now + 64) {
    Starts& first = starts_.front();
    const uint64_t limit = first.base + samples_;
    const Word before = limit < now ? first.marks & below(static_cast<unsigned>((std::min)(now - limit, uint64_t{64}))) : 0;
    const Word here = limit <= now ? first.marks ^ before : first.marks & below(static_cast<unsigned>(now + 64 - limit));
    if (here != 0) reached |= limit <= now ? here >> (now - limit) : here << (limit - now);
    goneBeforeLimit_ -= numberOf(before);
    first.marks ^= before | here;
    if (first.marks != 0) break;
    starts_.pop_front();
  }
  return reached;
}

Word StartTimes::whereNotLater(uint64_t now, Word completions, uint64_t nowGone) {
  const Word limits = takeReachedLimits(now);
  const Word notLater = whileAhead(goneBeforeLimit_, completions, limits << 1);
  goneBeforeLimit_ += static_cast<int64_t>(nowGone) - int64_t{numberOf(limits)};
  while (goneBeforeLimit_ > 0 && numberOf(starts_.front().marks) <= goneBeforeLimit_) {
    goneBeforeLimit_ -= numberOf(starts_.front().marks);
    starts_.pop_front();
  }
  return notLater;
}

CountStep::CountStep(uint64_t count, Limits limits) : most_(limits.most), later_(eventsLater(count - 1)) {
  if (limits.most != kNoLimit) newest_.emplace(limits.most);
  if (limits.least > count) oldest_.emplace(limits.least - 1);
  if (newest_ && oldest_) between_.emplace(limits.least, limits.most);
}

void CountStep::step(Words previous, Words event, Words startOver, OutWords out) {
  if (noneIn(previous) && !started_.open() && waiting() == 0) {
    std::ranges::fill(out, 0);
  } else {
    count(previous, event, startOver, out);
  }
  if (between_) between_->step(previous, out, startOver, out);
  now_ += out.size() * 64;
}

void CountStep::count(Words previous, Words event, Words startOver, OutWords out) {
  const bool limited = newest_ || oldest_;
  Counted counted;
  counted.openBeforeBlock = started_.open();
  std::visit([&](auto& later) {
    uint64_t waits = limited ? later.waiting() : 0;
    for (size_t i = 0; i < out.size(); ++i) {
      counted.ends[i] = event[i] | startOver[i];
      counted.openBefore[i] = started_.step(previous[i], counted.ends[i]);
      const Word begun = event[i] & counted.openBefore[i];
      out[i] = later.step(begun, event[i], startOver[i], limited ? &counted.evenIfBroken[i] : nullptr);
      if (!limited) continue;
      const uint64_t waitedBefore = waits + numberOf(begun);
      waits = later.waiting();
      counted.nowGone[i] = waitedBefore - waits;
    }
  }, later_);
  if (limited) keepInTime(previous, event, counted, out);
}

void CountStep::keepInTime(Words previous, Words event, const Counted& counted, OutWords out) {
  const auto used = [&](const BlockWords& block) { return Words(block).first(out.size()); };
  const auto notLater = [&](StartTimes& times, size_t i) {
    return times.whereNotLater(now_ + i * 64, counted.evenIfBroken[i], counted.nowGone[i]);
  };
  if (newest_) {
    BlockWords items;
    for (size_t i = 0; i < out.size(); ++i) items[i] = previous[i] | counted.ends[i];
    newest_->add(now_, previous, event, used(items), counted.openBeforeBlock);
    for (size_t i = 0; i < out.size(); ++i) out[i] &= notLater(*newest_, i);
  }
  if (oldest_) {
    BlockWords firstStarts;
    for (size_t i = 0; i < out.size(); ++i) firstStarts[i] = previous[i] & (counted.ends[i] | ~counted.openBefore[i]);
    oldest_->add(now_, used(firstStarts), event, used(counted.ends), counted.openBeforeBlock);
    for (size_t i = 0; i < out.size(); ++i) out[i] &= ~notLater(*oldest_, i);
  }
}

uint64_t CountStep::waiting() const {
  return std::visit([](const auto& later) { return later.waiting(); }, later_);
}

bool CountStep::open() const {
  if (!started_.open() && waiting() == 0) return false;
  return !newest_ || newest_->lastStart() + (std::min)(most_, kLongerThanAnyCapture) >= now_;
}

size_t CountStep::keptBytes() const {
  return std::visit([](const auto& later) { return later.keptBytes(); }, later_) +
         (newest_ ? newest_->keptBytes() : 0) + (oldest_ ? oldest_->keptBytes() : 0) +
         (between_ ? between_->keptBytes() : 0);
}

EdgeCountStep::EdgeCountStep(uint64_t leastEdges, uint64_t mostEdges) {
  if (leastEdges > 0) enough_.emplace(leastEdges);
  if (mostEdges != kNoLimit) tooMany_.emplace(mostEdges + 1);
}

void EdgeCountStep::step(Words begin, Words edges, Words end, OutWords out) {
  BlockWords scratch;
  const OutWords mark = std::span(scratch).first(out.size());
  for (size_t i = 0; i < out.size(); ++i) {
    mark[i] = begin[i] | end[i];
    out[i] = end[i] & open_.step(begin[i], end[i]);
  }
  BlockWords reachedScratch;
  const OutWords reached = std::span(reachedScratch).first(out.size());
  if (enough_) {
    enough_->step(begin, edges, mark, reached);
    for (size_t i = 0; i < out.size(); ++i) out[i] &= reached[i];
  }
  if (tooMany_) {
    tooMany_->step(begin, edges, mark, reached);
    for (size_t i = 0; i < out.size(); ++i) out[i] &= ~reached[i];
  }
}

void EdgeCountStep::Reached::step(Words begin, Words edges, Words mark, OutWords out) {
  counted_.step(begin, edges, mark, out);
  for (size_t i = 0; i < out.size(); ++i) out[i] |= seen_.step(out[i] & ~mark[i], mark[i]);
}

}
