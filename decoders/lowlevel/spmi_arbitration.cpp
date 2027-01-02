/*
 * SPDX-License-Identifier: MIT
 */

#include "spmi_arbitration.h"

#include <array>

#include "native_spmi.h"

namespace bitoscope::decoders_lowlevel {

namespace {

struct Shape {
  uint32_t cls;
  uint32_t clocks;
  uint32_t fixedBits;
};

constexpr std::array<Shape, 2> kShapes{{
    {NativeSpmi::kClassAlertRequest, 13, 0b1'0010'0000'0000},
    {NativeSpmi::kClassSecondaryRequest, 18, 0b10'0000'0010'0000'0000},
}};

constexpr uint32_t kAddressPlaces = 0b1010'1010;

uint32_t addressIn(uint32_t bits) {
  uint32_t address = 0;
  for (const uint32_t place : {7, 5, 3, 1}) address = address << 1 | (bits >> place & 1u);
  return address;
}

}

void SpmiArbitration::start(uint64_t begin) {
  begin_ = begin;
  value_ = 0;
  count_ = 0;
}

std::optional<SpmiArbitrationWon> SpmiArbitration::take(const MipiBit& bit) {
  if (!begin_) return std::nullopt;
  value_ = value_ << 1 | (bit.level ? 1u : 0u);
  ++count_;
  for (const Shape& shape : kShapes) {
    if (count_ != shape.clocks || (value_ & ~kAddressPlaces) != shape.fixedBits) continue;
    const SpmiArbitrationWon won{*begin_, bit.end, shape.cls, addressIn(value_)};
    stop();
    return won;
  }
  if (count_ == kShapes.back().clocks) stop();
  return std::nullopt;
}

}
