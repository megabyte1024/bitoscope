/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>

#include "ipc_decode_error.h"
#include "ipc_la_acquisition.h"

namespace bitoscope::ipc::la {

std::expected<Bytes, std::string> encodeCommand(const LaAcquisitionCommand& command);

std::expected<LaAcquisitionInfo, DecodeError> decodeInfo(std::span<const uint8_t> bytes);
std::expected<LaAcquisitionEvent, DecodeError> decodeEvent(std::span<const uint8_t> bytes);

}
