/*
 * SPDX-License-Identifier: MIT
 */

#include "decode_ring_encoding.h"

#include <format>
#include <limits>

#include "numbers_as_text.h"

namespace bitoscope::plugin_ring {

using display_text::withThousands;

std::expected<uint64_t, std::string> decodePayloadBytes(uint32_t encoding, uint32_t num_channels,
                                                        uint64_t num_samples) {
  if (encoding != kRingEncodingChannelPlanes && encoding != kRingEncodingSkip) {
    return std::unexpected(std::format("encoding {} is neither channel planes ({}) nor skip record ({})", encoding,
                                       kRingEncodingChannelPlanes, kRingEncodingSkip));
  }
  if (num_channels == 0) {
    return std::unexpected(std::string("chunk needs at least one channel"));
  }
  if (encoding == kRingEncodingSkip) {
    return (uint64_t{num_channels} + 7) / 8;
  }
  const uint64_t words = num_samples / 64 + (num_samples % 64 != 0 ? 1 : 0);
  if (words > std::numeric_limits<uint64_t>::max() / 8 / num_channels) {
    return std::unexpected(std::format("{} samples of {} channels do not fit 64-bit byte count",
                                       withThousands(num_samples), num_channels));
  }
  return words * 8 * num_channels;
}

}
