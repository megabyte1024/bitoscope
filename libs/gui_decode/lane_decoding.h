/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <optional>
#include <span>

#include "decoder_chain.h"
#include "decoder_config.h"
#include "decoder_registry.h"

namespace bitoscope::gui_decode {

std::optional<std::size_t> laneDecodingAs(std::span<const DecoderConfig> lanes,
                                          std::span<const decode::ChainInstance> wanted,
                                          const decode::DecoderRegistry& registry,
                                          std::span<const CapturedChannel> captured);

}
