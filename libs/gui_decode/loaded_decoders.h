/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "decoder_config.h"
#include "gui_decoders.h"

namespace bitoscope::gui_decode {

using DecoderSetup = std::vector<std::pair<std::string, std::string>>;

bool waitsForPrograms(const DecoderSetup& setup, const DecoderCatalog& catalog);

std::vector<std::size_t> everyEntryOf(const DecoderSetup& setup);

struct LoadedDecoders {
  std::vector<DecoderConfig> configs;
  std::vector<std::size_t> skipped;
  std::vector<std::string> problems;
};

LoadedDecoders loadDecoders(const DecoderSetup& setup, std::span<const std::string> presentation,
                            const bitoscope::decode::DecoderRegistry& registry, std::span<const CapturedChannel> channels);

}
