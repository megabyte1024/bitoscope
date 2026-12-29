/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

#include "row_spec.h"

namespace bitoscope::trigger_sentence {

enum class ValueRule { Is, IsNot, FromTo, NotFromTo, Below, Above };

struct ValueChoice {
  ValueRule rule = ValueRule::Is;
  uint32_t first = 0;
  uint32_t second = 0;
  bool operator==(const ValueChoice&) const = default;
};

ValueChoice valueChoice(const trigger_row::BusValue& value);
ValueChoice valueChoiceAs(const trigger_row::BusValue& value, ValueRule picked);

}
