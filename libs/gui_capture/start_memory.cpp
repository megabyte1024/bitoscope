/*
 * SPDX-License-Identifier: MIT
 */

#include "start_memory.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace bitoscope::gui_capture {

namespace {

RoomPlan smallestThatFits(std::span<const uint64_t> heldBytes, const CheckWithFreed& check) {
  using Answer = bitoscope::acquisition::MemoryCheck::Answer;
  auto asItIs = check(0);
  if (heldBytes.empty() || (asItIs && asItIs->answer == Answer::Fits)) return RoomPlan{std::move(asItIs), 0, {}};
  std::vector<uint64_t> freed{0};
  for (const uint64_t bytes : heldBytes) freed.push_back(freed.back() + bytes);
  RoomPlan best{check(freed.back()), heldBytes.size(), {}};
  if (!best.check) return RoomPlan{asItIs ? std::move(asItIs) : std::move(best.check), 0, {}};
  const bitoscope::acquisition::MemoryCheck most = *best.check;
  const auto asGood = [&](const std::expected<bitoscope::acquisition::MemoryCheck, std::string>& other) {
    return other && holdsAsMuch(*other, most);
  };
  if (asGood(asItIs)) return RoomPlan{std::move(asItIs), 0, {}};
  for (std::size_t tooFew = 0; best.letGo - tooFew > 1;) {
    const std::size_t middle = tooFew + (best.letGo - tooFew) / 2;
    auto other = check(freed[middle]);
    if (asGood(other)) {
      best = RoomPlan{std::move(other), middle, {}};
    } else {
      tooFew = middle;
    }
  }
  return best;
}

}

bool holdsAsMuch(const bitoscope::acquisition::MemoryCheck& now, const bitoscope::acquisition::MemoryCheck& told) {
  using Answer = bitoscope::acquisition::MemoryCheck::Answer;
  if (now.answer == Answer::Fits) return true;
  return told.answer == Answer::Warn && now.floor_samples >= told.floor_samples;
}

RoomPlan planRoom(std::span<const uint64_t> heldBytes, const CheckWithFreed& check,
                  const std::function<StillHolding()>& stillHolding) {
  StillHolding holding = stillHolding ? stillHolding() : StillHolding{};
  RoomPlan plan = smallestThatFits(heldBytes, check);
  plan.holding = std::move(holding);
  return plan;
}

}
