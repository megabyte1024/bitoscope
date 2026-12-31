/*
 * SPDX-License-Identifier: MIT
 */

#include "row_vocabularies.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "chain_inputs.h"
#include "decoder_stack.h"

namespace bitoscope::trigger_row {

namespace {

using trigger_items::Vocabulary;

template <typename Specs>
std::string namesOf(const Specs& specs) {
  std::string names;
  for (const auto& spec : specs) names += std::format("{}{}", names.empty() ? "" : ", ", spec.name);
  return names.empty() ? std::string("none") : names;
}

template <typename Specs>
bool hasName(const Specs& specs, std::string_view name) {
  return std::ranges::any_of(specs, [&](const auto& spec) { return spec.name == name; });
}

std::optional<std::string> channelProblem(const RowDecoder& used, const RowSpec& row, const decode::Decoder& decoder) {
  const std::vector<decode::ChannelSpec> channels = decoder.channels();
  for (const DecoderLine& line : used.lines) {
    if (line.line >= row.lines.size()) return std::format("decoder '{}': line is missing", used.name);
    if (hasName(channels, line.channel)) continue;
    std::string help = std::format("it has {}", namesOf(channels));
    if (hasName(decoder.options(), line.channel)) help = "it is option and belongs into 'options'";
    if (hasName(decoder.inputs(), line.channel)) {
      help = "it is input: write decoder and output that it reads, such as \"bus.mosi\"";
    }
    return std::format("decoder '{}' ({}) has no channel '{}'; {}", used.name, used.decoder, line.channel, help);
  }
  return std::nullopt;
}

std::optional<std::string> inputProblem(const RowDecoder& used, const decode::Decoder& decoder) {
  const std::vector<decode::InputSpec> inputs = decoder.inputs();
  for (const auto& [input, read] : used.reads) {
    if (hasName(inputs, input)) continue;
    const std::string help = hasName(decoder.channels(), input) ? "it is channel and needs line"
                                                                : std::format("it has {}", namesOf(inputs));
    return std::format("decoder '{}' ({}) has no input '{}'; {}", used.name, used.decoder, input, help);
  }
  return std::nullopt;
}

std::optional<std::string> optionProblem(const RowDecoder& used, const decode::Decoder& decoder) {
  const std::vector<decode::OptionSpec> options = decoder.options();
  for (const auto& [name, value] : used.options) {
    if (hasName(options, name) || std::ranges::contains(decoder.unsupportedOptions(), name)) continue;
    const std::string help = hasName(decoder.channels(), name) ? "it is channel and belongs beside 'options'"
                                                               : std::format("it has {}", namesOf(options));
    return std::format("decoder '{}' ({}) has no option '{}'; {}", used.name, used.decoder, name, help);
  }
  return std::nullopt;
}

using PlaceOf = std::function<std::expected<uint32_t, std::string>(const Line&)>;

struct MadeStack {
  std::vector<decode::ChainInstance> decoders;
  std::optional<std::string> problem;
};

class StackMaker {
 public:
  StackMaker(const RowSpec& row, const decode::DecoderRegistry& registry, const PlaceOf& placeOf)
      : row_(row), registry_(registry), placeOf_(placeOf) {}

  MadeStack stack(DecoderId top) {
    for (const DecoderId id : withThoseTheyRead(row_.decoders, {{top}})) {
      const RowDecoder& used = row_.decoders[id];
      if (!std::ranges::contains(registry_.names(), used.decoder)) {
        refuse(std::format("decoder '{}' ({}) is not available", used.name, used.decoder));
        continue;
      }
      auto decoder = registry_.create(used.decoder);
      if (!decoder) {
        refuse(std::format("decoder '{}': {}", used.name, decoder.error()));
        continue;
      }
      made_.decoders.push_back({used.decoder, used.name, std::move(*decoder), {}, {}});
      if (!made_.problem) setUp(used, made_.decoders.back());
      places_[id] = made_.decoders.size() - 1;
    }
    if (!made_.problem) decode::setWanted(made_.decoders);
    return std::move(made_);
  }

 private:
  void refuse(std::optional<std::string> problem) {
    if (!made_.problem) made_.problem = std::move(problem);
  }

  void setUp(const RowDecoder& used, decode::ChainInstance& instance) {
    decode::Decoder& decoder = *instance.decoder;
    refuse(channelProblem(used, row_, decoder));
    refuse(inputProblem(used, decoder));
    refuse(optionProblem(used, decoder));
    if (made_.problem) return;
    decode::ChannelMap channels;
    for (const DecoderLine& line : used.lines) {
      const auto place = placeOf_(row_.lines[line.line]);
      if (!place) return refuse(std::format("decoder '{}': {}", used.name, place.error()));
      channels[line.channel] = *place;
    }
    std::vector<decode::ReadFrom> reads;
    for (const auto& [input, read] : used.reads) {
      const auto place = places_.find(read.decoder);
      if (place == places_.end()) {
        return refuse(std::format("decoder '{}': decoder that input '{}' reads is missing", used.name, input));
      }
      const decode::ChainInstance& lower = made_.decoders[place->second];
      reads.push_back({input, lower.id, lower.decoder.get(), read.output});
      instance.inputs.push_back({input, place->second, read.output});
    }
    const auto configured = decode::configureReading(decoder, channels, used.options, reads, registry_);
    if (!configured) refuse(std::format("decoder '{}': {}", used.name, configured.error()));
  }

  const RowSpec& row_;
  const decode::DecoderRegistry& registry_;
  const PlaceOf& placeOf_;
  std::map<DecoderId, std::size_t> places_;
  MadeStack made_;
};

}

DecoderWords wordsOf(const RowSpec& row, DecoderId id, const decode::DecoderRegistry& decoders) {
  if (id >= row.decoders.size()) return {};
  const RowDecoder& used = row.decoders[id];
  MadeStack made = StackMaker(row, decoders, [](const Line& line) { return line.deviceChannel; }).stack(id);
  if (made.decoders.empty() || made.decoders.back().id != used.name) return {{}, made.problem.value_or("")};
  const decode::Decoder& decoder = *made.decoders.back().decoder;
  DecoderWords words{trigger_items::vocabularyOf(decoder), made.problem.value_or("")};
  std::vector<std::string> bound;
  for (const DecoderLine& line : used.lines) bound.push_back(line.channel);
  trigger_items::leaveOutUnbound(words.vocabulary, bound, used.name);
  if (made.problem) {
    words.vocabulary.kinds =
        trigger_items::vocabularyOf(decoder.annotationClasses(), decoder.rows(), decoder.options(), used.options).kinds;
  }
  return words;
}

std::expected<std::vector<decode::ChainInstance>, std::string> chainOf(const RowSpec& row, DecoderId decoder,
                                                                       std::span<const uint32_t> captured,
                                                                       const decode::DecoderRegistry& decoders) {
  const PlaceOf placeOf = [&](const Line& line) -> std::expected<uint32_t, std::string> {
    const auto found = std::ranges::find(captured, line.deviceChannel);
    if (found != captured.end()) return static_cast<uint32_t>(found - captured.begin());
    return std::unexpected(notCapturedText(line));
  };
  MadeStack made = StackMaker(row, decoders, placeOf).stack(decoder);
  if (made.problem) return std::unexpected(std::move(*made.problem));
  return std::move(made.decoders);
}

std::expected<std::vector<Vocabulary>, Problem> vocabulariesOf(const RowSpec& row,
                                                               const decode::DecoderRegistry& decoders) {
  if (auto checked = check(row); !checked) return std::unexpected(std::move(checked.error()));
  std::vector<Vocabulary> vocabularies(row.decoders.size());
  const std::vector<std::string> known = decoders.names();
  const auto isMissing = [&](DecoderId id) { return !std::ranges::contains(known, row.decoders[id].decoder); };
  for (const DecoderId id : decodersUsed(row)) {
    DecoderWords words = wordsOf(row, id, decoders);
    const bool leftToBind = std::ranges::any_of(withThoseTheyRead(row.decoders, {{id}}), isMissing);
    if (!words.problem.empty() && !leftToBind) return std::unexpected(Problem{std::nullopt, std::move(words.problem)});
    vocabularies[id] = std::move(words.vocabulary);
  }
  return vocabularies;
}

}
