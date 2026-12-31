/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "decoder.h"
#include "decoder_config.h"
#include "decoder_registry.h"
#include "stream.h"

namespace bitoscope::gui_decode {

std::string decoderListName(std::span<const DecoderConfig> configs, std::size_t index,
                            const bitoscope::decode::DecoderRegistry& registry);

std::string displayInstanceName(const DecoderConfig& config, const bitoscope::decode::DecoderRegistry& registry);

std::string storedInstanceId(std::string_view typed, std::string_view decoderName,
                             const bitoscope::decode::DecoderRegistry& registry);

std::string decoderBarName(std::span<const DecoderConfig> configs, std::size_t index,
                           const bitoscope::decode::DecoderRegistry& registry);

std::string inputLabel(const bitoscope::decode::InputSpec& spec);

std::string channelTooltip(const bitoscope::decode::ChannelSpec& spec);
std::string optionTooltip(const bitoscope::decode::OptionSpec& spec);
std::string inputTooltip(const bitoscope::decode::InputSpec& spec);

std::string bindingLabel(std::string_view binding, std::span<const DecoderConfig> configs,
                         const bitoscope::decode::DecoderRegistry& registry);

std::string decoderLaneLabel(const DecoderConfig& config, std::span<const DecoderConfig> configs,
                             const bitoscope::decode::DecoderRegistry& registry);

}
