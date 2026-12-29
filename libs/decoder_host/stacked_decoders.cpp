/*
 * SPDX-License-Identifier: MIT
 */

#include "stacked_decoders.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <utility>

#include "plugin_decoder.h"
#include "stream.h"

namespace bitoscope::decoder_host {

namespace dec = ipc::decoder;

namespace {

using Problem = std::optional<StackProblem>;

dec::DecoderInfo infoOf(const StackedDecoder& decoder) { return *decoder.programs->decoder(decoder.setup.decoder); }

std::string optionOf(const StackedDecoder& decoder, const std::string& option) {
  const auto chosen = std::ranges::find(decoder.setup.options, option, &dec::OptionValue::name);
  if (chosen != decoder.setup.options.end()) return chosen->value;
  const dec::DecoderInfo info = infoOf(decoder);
  const auto spec = std::ranges::find(info.options, option, &dec::OptionSpec::name);
  return spec == info.options.end() ? std::string() : spec->defaultValue;
}

uint32_t widthOf(const StackedDecoder& decoder, uint32_t width, const std::string& width_option) {
  if (width_option.empty()) return width;
  const std::string text = optionOf(decoder, width_option);
  uint32_t chosen = 0;
  (void)std::from_chars(text.data(), text.data() + text.size(), chosen);
  return chosen;
}

Problem problemWithLink(const StackRequest& request, size_t at, const StackLink& link) {
  const StackedDecoder& reader = request.decoders[at];
  const std::string& name = reader.setup.decoder;
  if (link.from >= request.decoders.size()) {
    return StackProblem{at,
                        std::format("input '{}' of decoder '{}' reads decoder that is not in stack", link.input, name)};
  }
  const StackedDecoder& lower = request.decoders[link.from];
  const std::string& lower_name = lower.setup.decoder;
  if (link.from == at) return StackProblem{at, std::format("decoder '{}' cannot read its own output", name)};
  if (link.from > at) {
    return StackProblem{at, std::format("decoder '{}' reads decoder '{}', which is not below it: "
                                        "decoders cannot read each other in circle",
                                        name, lower_name)};
  }
  const PluginDecoder reads(reader.programs, infoOf(reader));
  const std::vector<decode::InputSpec> inputs = reads.inputs();
  const auto input = std::ranges::find(inputs, link.input, &decode::InputSpec::name);
  if (input == inputs.end()) return StackProblem{at, std::format("decoder '{}' has no input '{}'", name, link.input)};
  if (std::ranges::count(reader.reads, link.input, &StackLink::input) > 1) {
    return StackProblem{at, std::format("input '{}' of decoder '{}' reads two outputs", link.input, name)};
  }
  const std::vector<decode::OutputSpec> outputs = PluginDecoder(lower.programs, infoOf(lower)).outputs();
  const auto output = std::ranges::find(outputs, link.output, &decode::OutputSpec::name);
  if (output == outputs.end()) {
    return StackProblem{link.from, std::format("decoder '{}' has no output '{}'", lower_name, link.output)};
  }
  const std::string& line = output->requires_channel;
  if (!line.empty() && !std::ranges::contains(lower.setup.channels, line, &dec::ChannelBinding::name)) {
    return StackProblem{link.from,
                        std::format("output '{}' of decoder '{}' needs its line '{}'", link.output, lower_name, line)};
  }
  const std::string& option = output->width_option;
  const std::string source = std::format("{}.{}", lower.called.empty() ? lower_name : lower.called, link.output);
  const auto fits =
      decode::checkBinding(decode::displayOf(reads), *input, source, *output, widthOf(lower, output->width, option),
                           option.empty() ? std::string() : std::format("{}={}", option, optionOf(lower, option)));
  if (!fits) return StackProblem{at, fits.error()};
  return std::nullopt;
}

Problem problemWithInputs(const StackRequest& request, size_t at) {
  const StackedDecoder& decoder = request.decoders[at];
  const std::string& name = decoder.setup.decoder;
  std::vector<std::string> needed;
  for (const dec::InputSpec& input : infoOf(decoder).inputs) {
    if (input.required) needed.push_back(input.name);
  }
  for (const dec::InputBinding& input : decoder.setup.inputs) needed.push_back(input.name);
  for (const StackLink& link : decoder.reads) {
    if (auto problem = problemWithLink(request, at, link)) return problem;
  }
  for (const std::string& input : needed) {
    if (std::ranges::contains(decoder.reads, input, &StackLink::input)) continue;
    return StackProblem{at, std::format("input '{}' of decoder '{}' reads no decoder", input, name)};
  }
  return std::nullopt;
}

bool isRead(const StackRequest& request, size_t at) {
  return std::ranges::any_of(request.decoders, [at](const StackedDecoder& reader) {
    return std::ranges::contains(reader.reads, at, &StackLink::from);
  });
}

Problem problemWithRowsAndLines(const StackRequest& request, size_t at) {
  const StackedDecoder& decoder = request.decoders[at];
  const std::string& name = decoder.setup.decoder;
  if (decoder.rows.empty() && !isRead(request, at)) {
    return StackProblem{at, std::format("trigger names no row of decoder '{}'", name)};
  }
  const dec::DecoderInfo info = infoOf(decoder);
  for (const uint32_t row : decoder.rows) {
    if (!std::ranges::contains(info.rows, row, &dec::Row::id)) {
      return StackProblem{at, std::format("decoder '{}' has no row {}", name, row)};
    }
  }
  if (!decoder.reads.empty() && decoder.setup.channels.empty()) return std::nullopt;
  if (const auto bytes = triggerLinesBytes(linesOf(request, at)); !bytes) return StackProblem{at, bytes.error()};
  return std::nullopt;
}

}

std::optional<StackProblem> problemOf(const StackRequest& request) {
  for (size_t at = 0; at < request.decoders.size(); ++at) {
    const StackedDecoder& decoder = request.decoders[at];
    if (decoder.programs->decoder(decoder.setup.decoder) != nullptr) continue;
    return StackProblem{at, std::format("decoder '{}' is not in decoder plugin '{}'", decoder.setup.decoder,
                                        decoder.programs->name())};
  }
  for (const auto problemWith : {problemWithInputs, problemWithRowsAndLines}) {
    for (size_t at = 0; at < request.decoders.size(); ++at) {
      if (auto problem = problemWith(request, at)) return problem;
    }
  }
  return std::nullopt;
}

std::vector<dec::InputBinding> inputsOf(const StackRequest& request, size_t decoder) {
  std::vector<dec::InputBinding> inputs;
  for (const StackLink& link : request.decoders[decoder].reads) {
    const StackedDecoder& lower = request.decoders[link.from];
    const dec::DecoderInfo info = infoOf(lower);
    const auto output = std::ranges::find(info.outputs, link.output, &dec::OutputSpec::name);
    inputs.push_back({link.input, output->type, widthOf(lower, output->width, output->widthOption)});
  }
  return inputs;
}

TriggerLinesPlan linesOf(const StackRequest& request, size_t decoder) {
  return {static_cast<uint32_t>(request.decoders[decoder].setup.channels.size()),
          request.decoders.back().setup.facts.sampleRateMilliHz, request.samples_per_window};
}

std::string saidBy(const StackedDecoder& decoder, std::string text) {
  const std::string& name = decoder.setup.decoder;
  if (!text.contains(std::format("decoder '{}'", name))) text = std::format("decoder '{}': {}", name, text);
  if (decoder.called.empty() || decoder.called == name) return text;
  return std::format("{} ('{}' in trigger)", text, decoder.called);
}

}
