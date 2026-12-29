/*
 * SPDX-License-Identifier: MIT
 */

#include "decoded_way.h"

#include <algorithm>
#include <bit>

namespace bitoscope::trigger_row {

using trigger_items::Completion;
using trigger_items::ItemMatcher;
using trigger_items::Taken;
using words::OutWords;
using words::Word;
using words::Words;

namespace {

uint64_t newestIn(Word events, uint64_t base) { return base + 63 - static_cast<unsigned>(std::countl_zero(events)); }

}

DecodedWay::DecodedWay(const BoundDecodedStep& step, LaneId lane, words::Limits limits, bool completesAtRun)
    : lane_(lane),
      limits_(limits),
      completesAtRun_(completesAtRun),
      matcher_(ItemMatcher::create(step.items, step.vocabulary).value()),
      starts_(step.items.number == 0 ? 1 : step.items.every) {}

void DecodedWay::step(uint64_t base, Words previous, Words broken, const ItemLanes& lanes, OutWords out) {
  const uint64_t next = base + out.size() * 64;
  auto item = lanes.waiting(lane_).begin();
  const auto end = lanes.waiting(lane_).end();
  for (size_t i = 0; i < out.size(); ++i) {
    const uint64_t word = base + i * 64;
    out[i] = 0;
    starts_.add(previous[i], word);
    for (; item != end && item->end < word + 64; ++item) {
      taken_.clear();
      matcher_.add({&*item, 1}, taken_);
      for (const Taken& taken : taken_) {
        starts_.itemBegins(taken.begin);
        if (taken.completion && completes(*taken.completion, broken[i], word)) {
          out[i] |= Word{1} << (taken.completion->end - word);
        }
      }
    }
    if (broken[i] != 0) lastBroken_ = newestIn(broken[i], word);
  }
  forget(next, lanes.laterItemsBeginAt(lane_, next));
}

bool DecodedWay::completes(const Completion& completion, Word broken, uint64_t base) {
  const uint64_t t = completion.end;
  if (t == 0) return completesAtRun_ && (broken & 1) == 0 && starts_.countsFor(0, completion.firstItem);
  if (t < limits_.least) return false;
  const Word brokenUpTo = broken & words::below(static_cast<unsigned>(t - base) + 1);
  uint64_t from = brokenUpTo != 0 ? newestIn(brokenUpTo, base) : lastBroken_;
  if (t > limits_.most) from = (std::max)(from, t - limits_.most);
  const ItemStarts::Answer answer = starts_.hasStart(from, t - limits_.least, completion.firstItem);
  forgotNeededStart_ = forgotNeededStart_ || answer == ItemStarts::Answer::Forgotten;
  return answer == ItemStarts::Answer::Yes;
}

void DecodedWay::forget(uint64_t next, uint64_t laterItemsBeginAt) {
  const uint64_t itemsAfterNext = starts_.items() + 1;
  const uint64_t oldestReached =
      itemsAfterNext > matcher_.itemsFromStart() ? itemsAfterNext - matcher_.itemsFromStart() : 0;
  if (next >= limits_.least) starts_.settle((std::min)(laterItemsBeginAt, next - limits_.least), oldestReached);
  const uint64_t tooLongAgo = next > limits_.most ? next - limits_.most : 0;
  starts_.forget((std::max)(lastBroken_, tooLongAgo), next);
}

}
