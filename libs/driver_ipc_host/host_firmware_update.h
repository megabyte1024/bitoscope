/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>

#include "ipc_decode_error.h"
#include "ipc_firmware_update.h"

namespace bitoscope::ipc::firmware {

std::expected<Bytes, std::string> encodeCommand(const FirmwareUpdateCommand& command);

std::expected<FirmwareUpdateInfo, DecodeError> decodeInfo(std::span<const uint8_t> bytes);
std::expected<UploadReply, DecodeError> decodeUploadReply(std::span<const uint8_t> bytes);
std::expected<CheckReply, DecodeError> decodeCheckReply(std::span<const uint8_t> bytes);
std::expected<CancelReply, DecodeError> decodeCancelReply(std::span<const uint8_t> bytes);
std::expected<FirmwareUpdateEvent, DecodeError> decodeEvent(std::span<const uint8_t> bytes);
std::expected<StatusReply, DecodeError> decodeStatusReply(std::span<const uint8_t> bytes);

}
