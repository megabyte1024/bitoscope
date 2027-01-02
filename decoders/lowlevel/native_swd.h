/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativeSwd final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kRowTransfers = 0;
  static constexpr uint32_t kRowFields = 1;
  static constexpr uint32_t kRowBus = 2;
  static constexpr uint32_t kRowErrors = 3;
  static constexpr uint32_t kRowBits = 4;

  static constexpr uint32_t kClassTransfer = 0;
  static constexpr uint32_t kClassWriteDp = 1;
  static constexpr uint32_t kClassReadDp = 2;
  static constexpr uint32_t kClassWriteAp = 3;
  static constexpr uint32_t kClassReadAp = 4;
  static constexpr uint32_t kClassOk = 5;
  static constexpr uint32_t kClassData = 6;
  static constexpr uint32_t kClassParity = 7;
  static constexpr uint32_t kClassWait = 8;
  static constexpr uint32_t kClassFault = 9;
  static constexpr uint32_t kClassNoAnswer = 10;
  static constexpr uint32_t kClassWrongAck = 11;
  static constexpr uint32_t kClassWrongRequestParity = 12;
  static constexpr uint32_t kClassWrongRequest = 13;
  static constexpr uint32_t kClassWrongDataParity = 14;
  static constexpr uint32_t kClassNoDpidrRead = 15;
  static constexpr uint32_t kClassShortLineReset = 16;
  static constexpr uint32_t kClassIncompleteTransfer = 17;
  static constexpr uint32_t kClassLineReset = 18;
  static constexpr uint32_t kClassJtagToSwd = 19;
  static constexpr uint32_t kClassSwdToJtag = 20;
  static constexpr uint32_t kClassSwdToDormant = 21;
  static constexpr uint32_t kClassJtagToDormant = 22;
  static constexpr uint32_t kClassSelectionAlert = 23;
  static constexpr uint32_t kClassSwdActivation = 24;
  static constexpr uint32_t kClassJtagActivation = 25;
  static constexpr uint32_t kClassUnknownActivation = 26;
  static constexpr uint32_t kClassIdle = 27;
  static constexpr uint32_t kClassBit = 28;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
