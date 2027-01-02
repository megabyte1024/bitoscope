/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativeI2s final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kDataLines = 2;
  static constexpr uint32_t kMaxSlots = 16;
  static constexpr uint32_t kMaxWordBits = 32;

  static constexpr uint32_t kRowValues = 0;
  static constexpr uint32_t kRowValues2 = 1;
  static constexpr uint32_t kRowHex = 2;
  static constexpr uint32_t kRowHex2 = 3;
  static constexpr uint32_t kRowBits = 4;
  static constexpr uint32_t kRowBits2 = 5;
  static constexpr uint32_t kRowErrors = 6;

  static constexpr uint32_t kClassLeft = 0;
  static constexpr uint32_t kClassRight = 1;
  static constexpr uint32_t kClassFirstSlot = 2;
  static constexpr uint32_t kClassLeftHex = kClassFirstSlot + kMaxSlots;
  static constexpr uint32_t kClassRightHex = kClassLeftHex + 1;
  static constexpr uint32_t kClassFirstSlotHex = kClassLeftHex + 2;
  static constexpr uint32_t kClassShortSlot = kClassFirstSlotHex + kMaxSlots;
  static constexpr uint32_t kClassMissingSlots = kClassShortSlot + 1;
  static constexpr uint32_t kClassBit = kClassShortSlot + 2;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> check(const plugin::DecodeJob& job) const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
