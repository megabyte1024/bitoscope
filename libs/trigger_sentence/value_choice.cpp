/*
 * SPDX-License-Identifier: MIT
 */

#include "value_choice.h"

#include <algorithm>
#include <cstddef>

namespace bitoscope::trigger_sentence {

using trigger_row::BusValue;

namespace {

uint32_t topOf(const BusValue& value) {
  const size_t width = value.lines.size();
  return width >= 32 ? UINT32_MAX : (uint32_t{1} << width) - 1;
}

}

ValueChoice valueChoice(const BusValue& value) {
  const uint32_t top = topOf(value);
  if (value.lowest == value.highest) return {value.inverted ? ValueRule::IsNot : ValueRule::Is, value.lowest, 0};
  if (value.inverted) return {ValueRule::NotFromTo, value.lowest, value.highest};
  if (value.lowest == 0 && value.highest < top) return {ValueRule::Below, value.highest + 1, 0};
  if (value.lowest != 0 && value.highest == top) return {ValueRule::Above, value.lowest - 1, 0};
  return {ValueRule::FromTo, value.lowest, value.highest};
}

ValueChoice valueChoiceAs(const BusValue& value, ValueRule picked) {
  const bool one = value.lowest == value.highest;
  switch (picked) {
    case ValueRule::Is:
    case ValueRule::IsNot:
      if (one && value.inverted == (picked == ValueRule::IsNot)) return {picked, value.lowest, 0};
      break;
    case ValueRule::FromTo:
    case ValueRule::NotFromTo:
      if (value.inverted == (picked == ValueRule::NotFromTo)) return {picked, value.lowest, value.highest};
      break;
    case ValueRule::Below:
      if (!value.inverted && value.lowest == 0 && value.highest != UINT32_MAX) return {picked, value.highest + 1, 0};
      break;
    case ValueRule::Above:
      if (!value.inverted && value.lowest != 0 && value.highest == (std::max)(topOf(value), value.lowest)) {
        return {picked, value.lowest - 1, 0};
      }
      break;
  }
  return valueChoice(value);
}

}
