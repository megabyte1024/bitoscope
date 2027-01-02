/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <bit>
#include <cstdint>

namespace bitoscope::decoders_lowlevel {

inline constexpr uint32_t kSwdRequestBits = 8;
inline constexpr uint32_t kSwdAnswerBits = 3;
inline constexpr uint32_t kSwdDataBits = 32;

inline constexpr uint32_t kSwdOk = 1;
inline constexpr uint32_t kSwdWait = 2;
inline constexpr uint32_t kSwdFault = 4;
inline constexpr uint32_t kSwdLineNotDriven = 7;

inline constexpr uint32_t kSwdReadOfDpidr = 0xA5;

struct SwdRequest {
  bool ap = false;
  bool read = false;
  uint32_t address = 0;
};

constexpr SwdRequest swdRequestOf(uint32_t bits) {
  return {.ap = (bits & 2) != 0, .read = (bits & 4) != 0, .address = (bits >> 1) & 0xC};
}

constexpr bool swdRequestParityFits(uint32_t bits) { return std::popcount((bits >> 1) & 0x1F) % 2 == 0; }

constexpr bool swdStartStopParkFit(uint32_t bits) { return (bits & 0xC1) == 0x81; }

constexpr bool swdRequestFits(uint32_t bits) { return swdStartStopParkFit(bits) && swdRequestParityFits(bits); }

constexpr uint32_t swdClocksWithData(uint32_t turnaround) {
  return kSwdRequestBits + kSwdAnswerBits + kSwdDataBits + 1 + 2 * turnaround;
}

constexpr uint32_t swdClocksWithoutData(uint32_t turnaround) {
  return kSwdRequestBits + kSwdAnswerBits + 2 * turnaround;
}

constexpr uint32_t swdFirstDataClock(const SwdRequest& request, uint32_t turnaround) {
  return kSwdRequestBits + turnaround + kSwdAnswerBits + (request.read ? 0 : turnaround);
}

}
