/*
 * SPDX-License-Identifier: MIT
 */

#include "chain_inputs.h"

#include <algorithm>
#include <format>
#include <utility>

#include "protocol_fit.h"

namespace bitoscope::decode {

std::expected<BoundInput, std::string> readOutput(std::string_view id, const Decoder& lower, std::string_view output) {
  const std::vector<OutputSpec> outputs = lower.outputs();
  const auto out = std::ranges::find(outputs, output, &OutputSpec::name);
  if (out == outputs.end()) {
    std::string names;
    for (const OutputSpec& o : outputs) names += std::format("{}{}", names.empty() ? "" : ", ", o.name);
    return std::unexpected(std::format("decoder '{}' has no output '{}'; its outputs: {}", id, output,
                                       names.empty() ? "(none)" : names));
  }
  if (!lower.outputAvailable(*out)) {
    return std::unexpected(std::format("{}'s output '{}' needs its channel '{}' bound", displayOf(lower), output,
                                       out->requires_channel));
  }
  return BoundInput{std::format("{}.{}", id, output), *out, lower.resolvedWidth(*out), lower.widthNote(*out), &lower};
}

std::expected<void, SettingRefusal> checkInputsFit(const Decoder& reader, const InputMap& inputs,
                                                   const DecoderRegistry& decoders) {
  for (const auto& [input, bound] : inputs) {
    if (auto fits = checkProtocolFit(reader, bound.source, *bound.from, bound.output, decoders); !fits) {
      return std::unexpected(SettingRefusal{std::move(fits.error()), {{SettingKind::Input, input}}});
    }
  }
  return {};
}

std::expected<void, std::string> configureReading(Decoder& decoder, const ChannelMap& channels,
                                                  const OptionMap& options, std::span<const ReadFrom> reads,
                                                  const DecoderRegistry& decoders) {
  InputMap inputs;
  for (const ReadFrom& read : reads) {
    auto bound = readOutput(read.id, *read.lower, read.output);
    if (!bound) return std::unexpected(std::move(bound.error()));
    inputs.emplace(read.input, std::move(*bound));
  }
  if (auto configured = decoder.configure(channels, options, inputs); !configured) return configured;
  if (auto fits = checkInputsFit(decoder, inputs, decoders); !fits) return std::unexpected(std::move(fits.error().why));
  return {};
}

void setWanted(std::span<ChainInstance> instances) {
  for (std::size_t from = 0; from < instances.size(); ++from) {
    ChainInstance& lower = instances[from];
    lower.wanted.clear();
    for (const OutputSpec& output : lower.decoder->outputs()) {
      const bool read = std::ranges::any_of(instances, [&](const ChainInstance& reader) {
        return std::ranges::any_of(reader.inputs, [&](const ChainBinding& b) {
          return b.from == from && b.output == output.name;
        });
      });
      if (read) lower.wanted.push_back(output.name);
    }
  }
}

}
