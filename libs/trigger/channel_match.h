/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

namespace bitoscope::trigger {

enum class MatchType {
  kNone,
  kZero,
  kOne,
  kRising,
  kFalling,
  kEdge,
};

struct ChannelMatch {
  uint32_t device_channel = 0;
  MatchType type = MatchType::kNone;
};

}
