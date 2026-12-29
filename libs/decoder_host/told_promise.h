/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>

#include "ipc_decoder.h"

namespace bitoscope::decoder_host {

std::expected<uint64_t, std::string> toldLateBy(const ipc::decoder::DecoderInfo& decoder,
                                                std::span<const uint32_t> rows,
                                                const ipc::decoder::CheckAnswer& answer);

std::string rowName(const ipc::decoder::DecoderInfo& decoder, uint32_t row);

std::string toldTooLateText(const ipc::decoder::DecoderInfo& decoder, uint32_t row);
std::string toldTooLateText(const ipc::decoder::DecoderInfo& decoder, std::string_view output);

std::string toldAfterEndText(const ipc::decoder::DecoderInfo& decoder, uint32_t row);
std::string toldAfterEndText(const ipc::decoder::DecoderInfo& decoder, std::string_view output);

uint64_t lateThrough(uint64_t lower_late, uint64_t upper_late);

}
