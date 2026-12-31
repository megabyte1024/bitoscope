/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string>
#include <string_view>

#include "decoder.h"
#include "stream.h"

namespace bitoscope::decode {

class DecoderRegistry;

std::string shownName(const std::string& typed, const std::string& stated);

std::string displayOf(const Decoder& decoder);
std::string displayOf(const ChannelSpec& channel);
std::string displayOf(const OptionSpec& option);
std::string displayOf(const AllowedValue& allowed);
std::string displayOf(const InputSpec& input);
std::string displayOf(const OutputSpec& output);

std::string displayOf(const DecoderRegistry& decoders, std::string_view id);

}
