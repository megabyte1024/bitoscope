/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

namespace bitoscope::plugin_ring {

inline constexpr uint32_t kRingEncodingChannelPlanes = 3;
inline constexpr uint32_t kRingEncodingSkip = 4;

std::expected<uint64_t, std::string> decodePayloadBytes(uint32_t encoding, uint32_t num_channels,
                                                        uint64_t num_samples);

}
