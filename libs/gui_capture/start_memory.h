/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "acquisition.h"

namespace bitoscope::gui_capture {

using CheckWithFreed =
    std::function<std::expected<bitoscope::acquisition::MemoryCheck, std::string>(uint64_t freedBytes)>;

struct StillHolding {
  std::vector<uint64_t> runs{};
  std::optional<uint64_t> frees{};
  std::vector<uint64_t> searches{};
  bool empty() const { return runs.empty() && !frees && searches.empty(); }
};

struct RoomPlan {
  std::expected<bitoscope::acquisition::MemoryCheck, std::string> check;
  std::size_t letGo = 0;
  StillHolding holding{};
};

bool holdsAsMuch(const bitoscope::acquisition::MemoryCheck& now, const bitoscope::acquisition::MemoryCheck& told);

RoomPlan planRoom(std::span<const uint64_t> heldBytes, const CheckWithFreed& check,
                  const std::function<StillHolding()>& stillHolding = {});

}
