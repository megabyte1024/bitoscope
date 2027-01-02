/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

enum class WiegandClass : uint32_t {
  zero,
  one,
  facilityCode,
  cardNumber,
  evenParity,
  oddParity,
  key,
  keyStar,
  keyHash,
  h10301,
  h10306,
  corporate1000,
  h10304,
  h10302,
  longMessage,
  wrongParity,
  bothLow,
  pulseTooShort,
  pulseTooLong,
  pulsesTooClose,
  noPause,
  bitsOfValue = 100,
};

enum class WiegandLayout : uint8_t { byLength, h10302, numbersOnly };

struct WiegandBit {
  uint64_t begin = 0;
  uint64_t end = 0;
  bool value = false;
};

std::vector<plugin::AnnotationClass> wiegandClasses();

class WiegandMessages {
 public:
  WiegandMessages(WiegandLayout layout, plugin::Annotations& out) : layout_(layout), out_(out) {}
  WiegandMessages(const WiegandMessages&) = delete;
  WiegandMessages& operator=(const WiegandMessages&) = delete;

  void take(std::span<const WiegandBit> bits);

 private:
  void number(std::span<const WiegandBit> bits);
  bool key(std::span<const WiegandBit> bits);
  void text(std::span<const WiegandBit> bits, WiegandClass cls, std::string_view words);

  WiegandLayout layout_;
  plugin::Annotations& out_;
};

}
