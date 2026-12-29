/*
 * SPDX-License-Identifier: MIT
 */

#include "word_steps.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <utility>

namespace bitoscope::trigger_row::words {

namespace {

Word loadWord(const uint8_t* bytes) {
  Word word = 0;
  std::memcpy(&word, bytes, sizeof(word));
  if constexpr (std::endian::native == std::endian::big) word = std::byteswap(word);
  return word;
}

void anyOfLast(unsigned samples, Words events, BlockWords& out) {
  if (samples == 0) {
    out.fill(0);
    return;
  }
  std::ranges::copy(events, out.begin());
  for (unsigned have = 1; have < samples;) {
    const unsigned more = (std::min)(have, samples - have);
    for (size_t i = events.size() - 1; i > 0; --i) out[i] |= (out[i] << more) | (out[i - 1] >> (64 - more));
    out[0] |= out[0] << more;
    have += more;
  }
}

Word reaching(uint64_t samples) { return below(static_cast<unsigned>((std::min)(samples, uint64_t{64}))); }

struct LastSamples {
  static constexpr size_t kBeforeBlock = 2;
  using WithBefore = std::array<Word, kBlockWords + kBeforeBlock>;

  WithBefore start{};
  WithBefore event{};
  WithBefore eventSinceStart{};
};

LastSamples::WithBefore withWordBefore(Word before, Words block) {
  LastSamples::WithBefore words{};
  words[LastSamples::kBeforeBlock - 1] = before;
  std::ranges::copy(block, words.begin() + LastSamples::kBeforeBlock);
  return words;
}

LastSamples followedBy(const LastSamples& older, const LastSamples& newer, unsigned newerSamples) {
  const auto before = [&](const LastSamples::WithBefore& words, size_t i) {
    return (words[i] << newerSamples) | (words[i - 1] >> (64 - newerSamples));
  };
  LastSamples both;
  for (size_t i = 1; i < both.start.size(); ++i) {
    const Word startBefore = before(older.start, i);
    both.start[i] = newer.start[i] | startBefore;
    both.event[i] = newer.event[i] | before(older.event, i);
    both.eventSinceStart[i] =
        newer.eventSinceStart[i] | before(older.eventSinceStart, i) | (startBefore & newer.event[i]);
  }
  return both;
}

}

void conditionWords(std::span<const LineBytes> lines, const Condition& condition, size_t firstWord,
                    std::span<Word> out, StepCombine combine) {
  const bool all = combine == StepCombine::kAnd;
  std::ranges::fill(out, all ? kAll : 0);
  for (const LineTest& test : condition) {
    const LineBytes& line = lines[test.line];
    const uint8_t* bytes = line.bytes.data() + firstWord * 8;
    const bool before = firstWord != 0 ? (bytes[-1] >> 7) != 0 : line.sampleBefore.value_or((bytes[0] & 1) != 0);
    const Word any = bitoscope::trigger::foldWholeSteps(test.test, combine, {bytes, out.size() * 8}, before, out);
    if (all && any == 0) return;
  }
}

void valueWords(std::span<const LineBytes> lines, std::span<const uint32_t> valueLines, uint32_t lowest,
                uint32_t highest, size_t firstWord, std::span<Word> out) {
  std::array<Word, kBlockWords> outside{};
  std::array<Word, kBlockWords> likeLowest;
  std::array<Word, kBlockWords> likeHighest;
  likeLowest.fill(kAll);
  likeHighest.fill(kAll);
  for (size_t bit = valueLines.size(); bit-- > 0;) {
    const uint8_t* bytes = lines[valueLines[bit]].bytes.data() + firstWord * 8;
    const Word low = ((lowest >> bit) & 1) != 0 ? kAll : 0;
    const Word high = ((highest >> bit) & 1) != 0 ? kAll : 0;
    for (size_t i = 0; i < out.size(); ++i) {
      const Word line = loadWord(bytes + i * 8);
      outside[i] |= (likeLowest[i] & low & ~line) | (likeHighest[i] & ~high & line);
      likeLowest[i] &= ~(line ^ low);
      likeHighest[i] &= ~(line ^ high);
    }
  }
  for (size_t i = 0; i < out.size(); ++i) out[i] = ~outside[i];
}

QuietStep::QuietStep(uint64_t quietSamples, Keep keep)
    : words_(quietSamples / 64),
      bits_(static_cast<unsigned>(quietSamples % 64)),
      firstOnly_(keep == Keep::FirstStart) {}

void QuietStep::step(Words previous, Words change, OutWords out) {
  if (words_ == 0) {
    stepWithinWord(previous, change, out);
  } else {
    stepOverWords(previous, change, out);
  }
}

void QuietStep::stepWithinWord(Words previous, Words change, OutWords out) {
  if (bits_ == 0) {
    std::ranges::copy(previous, out.begin());
    return;
  }
  BlockWords disturbed;
  anyOfLast(bits_, change, disturbed);
  out[0] = ((previous[0] << bits_) & ~disturbed[0]) | (due_ & beforeFirst(change[0]));
  for (size_t i = 1; i < out.size(); ++i) {
    out[i] = ((previous[i] << bits_) | (previous[i - 1] >> (64 - bits_))) & ~disturbed[i];
  }
  due_ = (previous.back() & fromLast(change.back())) >> (64 - bits_);
}

void QuietStep::stepOverWords(Words previous, Words change, OutWords out) {
  for (size_t i = 0; i < out.size(); ++i, ++now_) {
    Word due = 0;
    while (!starts_.empty() && starts_.front().at + words_ <= now_) {
      const Start& start = starts_.front();
      if (start.at + words_ == now_) {
        due |= start.word << bits_;
        break;
      }
      if (bits_ != 0) due |= start.word >> (64 - bits_);
      starts_.pop_front();
    }
    out[i] = due & beforeFirst(change[i]);
    starts_.clearIf(change[i] != 0);
    Word kept = previous[i] & fromLast(change[i]);
    if (firstOnly_) kept = starts_.empty() ? kept & (0 - kept) : 0;
    starts_.pushIf(kept != 0, {now_, kept});
  }
}

Recent::Recent(uint64_t reachSamples) : reach_(reachSamples) {}

void Recent::step(Words events, OutWords out) {
  if (reach_ <= 64) {
    BlockWords near;
    anyOfLast(static_cast<unsigned>(reach_), events, near);
    out[0] = (near[0] << 1) | below(static_cast<unsigned>(left_));
    for (size_t i = 1; i < out.size(); ++i) out[i] = (near[i] << 1) | (near[i - 1] >> 63);
    const auto sinceLast = static_cast<unsigned>(std::countl_zero(events.back()));
    left_ = reach_ > sinceLast ? reach_ - sinceLast : 0;
    return;
  }
  uint64_t left = left_;
  for (size_t i = 0; i < out.size(); ++i) {
    const Word event = events[i];
    out[i] = reaching(left) | ~(event ^ (event - 1));
    const uint64_t leftOver = left > 64 ? left - 64 : 0;
    left = event != 0 ? reach_ - static_cast<unsigned>(std::countl_zero(event)) : leftOver;
  }
  left_ = left;
}

LaterStep::LaterStep(uint64_t minSamples, uint64_t maxSamples)
    : delaySamples_((std::max)(minSamples, uint64_t{1}) - 1),
      delay_(delaySamples_, maxSamples == kNoLimit ? QuietStep::Keep::FirstStart : QuietStep::Keep::EveryStart) {
  if (maxSamples != kNoLimit) recent_.emplace(maxSamples - delaySamples_);
}

void LaterStep::step(Words previous, Words event, Words startOver, OutWords out) {
  BlockWords delayed;
  if (delaySamples_ != 0) {
    const OutWords later = std::span(delayed).first(out.size());
    delay_.step(previous, startOver, later);
    previous = later;
  }
  Waiting waiting = waiting_;
  for (size_t i = 0; i < out.size(); ++i) out[i] = event[i] & waiting.step(previous[i], startOver[i]);
  waiting_ = waiting;
  if (!recent_) return;
  BlockWords reached;
  recent_->step(previous, std::span(reached).first(out.size()));
  for (size_t i = 0; i < out.size(); ++i) out[i] &= reached[i];
}

SeenSinceStart::SeenSinceStart(size_t kindsOfEvents, Limits limits) : most_(limits.most), kinds_(kindsOfEvents) {
  if (limits.least > 0) notTooEarly_.emplace(limits.least, limits.most);
}

void SeenSinceStart::step(Words starts, std::span<const Words> events, Words broken, OutWords out) {
  const bool anyStartCounts = open() || !noneIn(starts);
  std::ranges::fill(out, anyStartCounts ? kAll : 0);
  if (!anyStartCounts) return;
  keepUnbroken(starts, events, broken, out);
  const bool startCountsToEndOfItsWord = most_ >= 63;
  if (!startCountsToEndOfItsWord) {
    keepNotTooLateWithinWord(starts, events, out);
  } else if (most_ != kNoLimit) {
    keepNotTooLate(starts, events, out);
  }
  if (!notTooEarly_) return;
  notTooEarly_->step(starts, out, broken, out);
  for (size_t i = 0; i < out.size(); ++i) out[i] &= ~broken[i];
}

void SeenSinceStart::keepUnbroken(Words starts, std::span<const Words> events, Words broken, OutWords out) {
  const bool allSeenForGood = noneIn(broken) && std::ranges::all_of(kinds_, [](const Kind& kind) { return kind.seen.open(); });
  if (allSeenForGood) return;
  BlockWords openSinceStart;
  for (size_t i = 0; i < out.size(); ++i) {
    openSinceStart[i] = starts[i] | (open_.step(starts[i], broken[i]) & ~broken[i]);
  }
  for (size_t k = 0; k < kinds_.size(); ++k) {
    for (size_t i = 0; i < out.size(); ++i) {
      const Word seen = events[k][i] & openSinceStart[i];
      out[i] &= seen | (kinds_[k].seen.step(seen, broken[i]) & ~broken[i]);
    }
  }
}

void SeenSinceStart::keepNotTooLate(Words starts, std::span<const Words> events, OutWords out) {
  std::array<uint64_t, kBlockWords> leftOfOlder;
  for (size_t i = 0; i < out.size(); ++i) leftOfOlder[i] = std::exchange(newestLeft_, leftAfter(starts[i], newestLeft_));
  for (size_t k = 0; k < kinds_.size(); ++k) {
    uint64_t& seenLeft = kinds_[k].seenLeft;
    for (size_t i = 0; i < out.size(); ++i) {
      const Word event = events[k][i];
      const Word seen = event & ~beforeFirst(starts[i]);
      const Word sinceOlderStart = reaching(leftOfOlder[i]) & (reaching(seenLeft) | ~beforeFirst(event));
      out[i] &= ~beforeFirst(seen) | sinceOlderStart;
      seenLeft = leftAfter(starts[i] & upToLast(event), event != 0 ? leftOfOlder[i] : seenLeft);
    }
  }
}

void SeenSinceStart::keepNotTooLateWithinWord(Words starts, std::span<const Words> events, OutWords out) {
  const auto wanted = static_cast<unsigned>(most_) + 1;
  LastSamples one;
  one.start = withWordBefore(startsBefore_, starts);
  for (size_t k = 0; k < kinds_.size(); ++k) {
    one.event = withWordBefore(kinds_[k].eventsBefore, events[k]);
    for (size_t i = 0; i < one.start.size(); ++i) one.eventSinceStart[i] = one.start[i] & one.event[i];
    LastSamples all = one;
    unsigned have = 1;
    for (unsigned digit = std::bit_floor(wanted) / 2; digit != 0; digit /= 2) {
      all = followedBy(all, all, have);
      have *= 2;
      if ((wanted & digit) == 0) continue;
      all = followedBy(all, one, 1);
      have += 1;
    }
    for (size_t i = 0; i < out.size(); ++i) out[i] &= all.eventSinceStart[i + LastSamples::kBeforeBlock];
    kinds_[k].eventsBefore = events[k].back();
  }
  startsBefore_ = starts.back();
  newestLeft_ = leftAfter(starts.back(), 0);
}

uint64_t SeenSinceStart::leftAfter(Word starts, uint64_t leftOfOlder) const {
  const uint64_t left = starts != 0 ? most_ : leftOfOlder;
  const uint64_t passed = starts != 0 ? static_cast<uint64_t>(std::countl_zero(starts)) : 64;
  return left > passed ? left - passed : 0;
}

Pauses::Pauses(uint64_t pauseSamples) : calm_(pauseSamples) {}

void Pauses::step(Words edges, uint64_t base, OutWords firstEdges, OutWords over) {
  BlockWords scratch;
  const OutWords starts = std::span(scratch).first(edges.size());
  std::ranges::copy(edges, starts.begin());
  starts[0] |= atRun(base);
  calm_.step(starts, starts, over);
  for (size_t i = 0; i < edges.size(); ++i) firstEdges[i] = edges[i] & paused_.step(over[i], edges[i]);
}

CalmAfterStep::CalmAfterStep(uint64_t calmSamples, Limits limits)
    : mayBeginAtOnce_(limits.least <= calmSamples ? kAll : 0),
      later_(limits.least > calmSamples ? limits.least - calmSamples : 1,
             limits.most == kNoLimit ? kNoLimit : limits.most - calmSamples),
      calm_(calmSamples) {
  if (limits.least > calmSamples) atEarliest_.emplace(QuietStep(limits.least), Recent(calmSamples));
}

void CalmAfterStep::step(Words previous, Begins begins, Words disturbed, Words broken, OutWords out) {
  const size_t words = out.size();
  BlockWords laterBegins;
  BlockWords breaks;
  for (size_t i = 0; i < words; ++i) laterBegins[i] = begins.later[i] & ~broken[i];
  for (size_t i = 0; i < words; ++i) breaks[i] = disturbed[i] | broken[i];
  BlockWords begun;
  later_.step(previous, laterBegins, broken, std::span(begun).first(words));
  for (size_t i = 0; i < words; ++i) begun[i] |= previous[i] & begins.atPrevious[i] & mayBeginAtOnce_;
  calm_.step(std::span(begun).first(words), std::span(breaks).first(words), out);
  if (atEarliest_) addCalmAtEarliest(previous, disturbed, broken, out);
}

void CalmAfterStep::addCalmAtEarliest(Words previous, Words disturbed, Words broken, OutWords out) {
  BlockWords passed;
  BlockWords disturbedBefore;
  atEarliest_->passed.step(previous, broken, std::span(passed).first(out.size()));
  atEarliest_->disturbed.step(disturbed, std::span(disturbedBefore).first(out.size()));
  for (size_t i = 0; i < out.size(); ++i) out[i] |= passed[i] & ~(disturbed[i] | disturbedBefore[i]);
}

QuietAfterStep::QuietAfterStep(uint64_t quietSamples, Limits limits) : calm_(quietSamples, limits) {}

void QuietAfterStep::step(Words previous, Words change, Words broken, OutWords out) {
  calm_.step(previous, {previous, change}, change, broken, out);
}

LastsAfterStep::LastsAfterStep(uint64_t afterSamples, Limits limits) : calm_(afterSamples, limits) {}

void LastsAfterStep::step(Words previous, Words holds, Words broken, OutWords out) {
  BlockWords begins;
  BlockWords ends;
  for (size_t i = 0; i < holds.size(); ++i) {
    begins[i] = holds[i] & ~((holds[i] << 1) | heldBefore_);
    heldBefore_ = holds[i] >> 63;
    ends[i] = ~holds[i];
  }
  const auto used = [&](const BlockWords& words) { return Words(words).first(holds.size()); };
  calm_.step(previous, {holds, used(begins)}, used(ends), broken, out);
}

TogetherStep::TogetherStep(size_t lines, uint64_t withinMaxSamples) : recent_(lines, Recent(withinMaxSamples)) {}

void TogetherStep::step(std::span<const Words> edges, OutWords out) {
  BlockWords any{};
  std::ranges::fill(out, kAll);
  for (size_t line = 0; line < edges.size(); ++line) {
    BlockWords reached;
    recent_[line].step(edges[line], std::span(reached).first(out.size()));
    for (size_t i = 0; i < out.size(); ++i) {
      any[i] |= edges[line][i];
      out[i] &= edges[line][i] | reached[i];
    }
  }
  for (size_t i = 0; i < out.size(); ++i) out[i] &= any[i];
}

}
