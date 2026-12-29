/*
 * SPDX-License-Identifier: MIT
 */

#include "item_order.h"

#include <tuple>

namespace bitoscope::trigger_items {

bool comesBefore(const DecodedItem& one, const DecodedItem& other) {
  return std::tie(one.end, one.begin, one.row, one.kind, one.value) <
         std::tie(other.end, other.begin, other.row, other.kind, other.value);
}

}
