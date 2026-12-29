/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "item_rule.h"

namespace bitoscope::trigger_items {

struct SourceNews {
  std::vector<DecodedItem> items{};
  uint64_t knownTo = 0;
  uint64_t laterItemsBeginAt = 0;
  std::optional<std::string> failure{};
  std::optional<std::string> toldAfterEnd{};
};

}
