/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativeParallel final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kDataLines = 16;
  static constexpr uint32_t kValueDigits = 16;

  static constexpr uint32_t kRowValues = 0;
  static constexpr uint32_t kRowErrors = 1;

  static constexpr uint32_t kClassValue = 0;
  static constexpr uint32_t kClassIncomplete = kClassValue + kValueDigits;
  static constexpr uint32_t kClassBeganBefore = kClassIncomplete + 1;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> check(const plugin::DecodeJob& job) const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
