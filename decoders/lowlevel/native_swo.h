/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"
#include "trace_output.h"

namespace bitoscope::decoders_lowlevel {

class NativeSwo final : public plugin::ProtocolDecoder, public TraceIds {
 public:
  static constexpr uint32_t kClassFramingError = 91;
  static constexpr uint32_t kClassWrongManchester = 92;
  static constexpr uint32_t kClassIncompleteByte = 93;
  static constexpr uint32_t kClassNoBitRate = 94;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> check(const plugin::DecodeJob& job) const override;
  uint64_t lateSamples(const plugin::DecodeJob& job) const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
