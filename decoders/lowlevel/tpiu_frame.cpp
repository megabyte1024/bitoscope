/*
 * SPDX-License-Identifier: MIT
 */

#include "tpiu_frame.h"

namespace bitoscope::decoders_lowlevel {

bool isReservedTpiuSource(uint32_t source) {
  constexpr uint32_t kFirstReservedSource = 0x70;
  constexpr uint32_t kFlushSource = 0x7B;
  constexpr uint32_t kTriggerSource = 0x7D;
  return source >= kFirstReservedSource && source != kFlushSource && source != kTriggerSource;
}

bool hasReservedSource(const TpiuFrameValues& frame) {
  bool reserved = false;
  forEachTpiuSourceNamed(frame, [&reserved](uint32_t source) { reserved = reserved || isReservedTpiuSource(source); });
  return reserved;
}

}
