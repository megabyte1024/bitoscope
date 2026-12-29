/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <vector>

#include "row_spec.h"

namespace bitoscope::trigger_row {

std::vector<DecoderId> withThoseTheyRead(std::span<const RowDecoder> decoders, std::span<const DecoderId> named);

std::vector<DecoderId> decodersUsed(const RowSpec& row);

std::vector<DecoderId> circleIn(std::span<const RowDecoder> decoders);

struct DecoderSettings {
  std::string decoder;
  std::map<std::string, uint32_t> channels{};
  std::map<std::string, std::string> options{};
  std::map<std::string, ReadOutput> reads{};
  bool operator==(const DecoderSettings&) const = default;
};

using StackSettings = std::vector<DecoderSettings>;

StackSettings settingsOf(const RowSpec& row, DecoderId decoder);

}
