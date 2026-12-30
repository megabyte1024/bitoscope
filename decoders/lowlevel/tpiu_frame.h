/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstdint>

namespace bitoscope::decoders_lowlevel {

inline constexpr uint32_t kTpiuFrameBytes = 16;
inline constexpr uint32_t kTpiuUnknownSource = 0x100;
inline constexpr uint32_t kTpiuNullSource = 0;
inline constexpr uint32_t kTpiuFullSyncFirstHalf = 0xFFFF;
inline constexpr uint32_t kTpiuHalfSync = 0x7FFF;

using TpiuFrameValues = std::array<uint8_t, kTpiuFrameBytes>;

bool isReservedTpiuSource(uint32_t source);

template <typename OnSource>
void forEachTpiuSourceNamed(const TpiuFrameValues& frame, OnSource&& onSource) {
  for (uint32_t place = 0; place < kTpiuFrameBytes - 1; place += 2) {
    if ((frame[place] & 1u) != 0) onSource(uint32_t{frame[place]} >> 1);
  }
}

bool hasReservedSource(const TpiuFrameValues& frame);

template <typename OnByte>
uint32_t readTpiuFrame(const TpiuFrameValues& frame, uint32_t source, OnByte&& onByte) {
  constexpr uint32_t kLowBitsPlace = kTpiuFrameBytes - 1;
  for (uint32_t place = 0; place < kLowBitsPlace; place += 2) {
    const uint32_t lowBit = (uint32_t{frame[kLowBitsPlace]} >> (place / 2)) & 1u;
    const bool hasSecond = place + 1 < kLowBitsPlace;
    const bool namesSource = (frame[place] & 1u) != 0;
    if (!namesSource) {
      onByte(place, source, static_cast<uint8_t>(frame[place] | lowBit));
      if (hasSecond) onByte(place + 1, source, frame[place + 1]);
      continue;
    }
    const uint32_t named = uint32_t{frame[place]} >> 1;
    const bool secondIsOfOldSource = lowBit != 0;
    if (hasSecond) onByte(place + 1, secondIsOfOldSource ? source : named, frame[place + 1]);
    source = named;
  }
  return source;
}

}
