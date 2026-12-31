/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>

#include "ipc_decode_error.h"
#include "ipc_frame.h"
#include "ipc_messages.h"

namespace bitoscope::ipc {

std::expected<Frame, std::string> encodeFrame(const HostMessage& message);

std::expected<PluginMessage, DecodeError> decodePluginMessage(std::span<const uint8_t> bytes);

}
