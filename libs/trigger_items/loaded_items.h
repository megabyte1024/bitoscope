/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <vector>

#include "item_rule.h"

namespace bitoscope::trigger_items {

struct LoadedItems {
  std::vector<DecodedItem> items{};
  std::vector<uint32_t> incompleteRows{};
};

}
