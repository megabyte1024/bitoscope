/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>

#include "ipc_decode_error.h"
#include "ipc_signal_generator.h"

namespace bitoscope::ipc::siggen {

std::expected<Bytes, std::string> encodeCommand(const SignalGeneratorCommand& command);
std::expected<Bytes, std::string> encodeSquare(const SquareWaveParams& params);

std::expected<SignalGeneratorInfo, DecodeError> decodeInfo(std::span<const uint8_t> bytes);

}
