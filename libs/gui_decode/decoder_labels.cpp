/*
 * SPDX-License-Identifier: MIT
 */

#include "decoder_labels.h"

#include <algorithm>
#include <format>
#include <utility>

#include "spec_display.h"

namespace bitoscope::gui_decode {

namespace decode = bitoscope::decode;

namespace {

std::string starredIf(std::string label, bool required) { return required ? std::format("{} *", label) : label; }

bool isNumbered(std::string_view text, std::string_view name) {
  if (name.empty() || !text.starts_with(name)) return false;
  const std::string_view number = text.substr(name.size());
  if (number.empty()) return true;
  return number.size() > 1 && number.front() == '-' &&
         std::all_of(number.begin() + 1, number.end(), [](char c) { return c >= '0' && c <= '9'; });
}

}

std::string decoderListName(std::span<const DecoderConfig> configs, std::size_t index,
                            const decode::DecoderRegistry& registry) {
  const DecoderConfig& config = configs[index];
  const auto kind = std::count_if(configs.begin(), configs.begin() + static_cast<std::ptrdiff_t>(index),
                                  [&](const DecoderConfig& c) { return c.decoderName() == config.decoderName(); });
  return std::format("{} #{}", decode::displayOf(registry, config.decoderName()), kind + 1);
}

std::string displayInstanceName(const DecoderConfig& config, const decode::DecoderRegistry& registry) {
  const std::string& own = config.decoderName();
  if (!isNumbered(config.id(), own)) return config.id();
  return std::format("{}{}", decode::displayOf(registry, own), config.id().substr(own.size()));
}

std::string storedInstanceId(std::string_view typed, std::string_view decoderName,
                             const decode::DecoderRegistry& registry) {
  const std::string shown = decode::displayOf(registry, decoderName);
  if (!isNumbered(typed, shown)) return std::string(typed);
  return std::format("{}{}", decoderName, typed.substr(shown.size()));
}

std::string decoderBarName(std::span<const DecoderConfig> configs, std::size_t index,
                           const decode::DecoderRegistry& registry) {
  const DecoderConfig& config = configs[index];
  return isNumbered(config.id(), config.decoderName()) ? decoderListName(configs, index, registry) : config.id();
}

std::string inputLabel(const decode::InputSpec& spec) { return starredIf(decode::displayOf(spec), spec.required); }

std::string channelTooltip(const decode::ChannelSpec& spec) { return spec.description; }
std::string optionTooltip(const decode::OptionSpec& spec) { return spec.description; }
std::string inputTooltip(const decode::InputSpec& spec) { return spec.description; }

std::string bindingLabel(std::string_view binding, std::span<const DecoderConfig> configs,
                         const decode::DecoderRegistry& registry) {
  const std::size_t dot = binding.find('.');
  if (dot == std::string_view::npos) return std::string(binding);
  const std::string_view id = binding.substr(0, dot);
  const std::string_view output = binding.substr(dot + 1);
  const auto config = std::find_if(configs.begin(), configs.end(), [&](const DecoderConfig& c) { return c.id() == id; });
  if (config == configs.end()) return std::string(binding);
  const auto decoder = registry.create(config->decoderName());
  if (!decoder) return std::string(binding);
  for (const decode::OutputSpec& spec : (*decoder)->outputs()) {
    if (spec.name == output) {
      return std::format("{}.{}", displayInstanceName(*config, registry), decode::displayOf(spec));
    }
  }
  return std::string(binding);
}

std::string decoderLaneLabel(const DecoderConfig& config, std::span<const DecoderConfig> configs,
                             const decode::DecoderRegistry& registry) {
  const std::string decoder = decode::displayOf(registry, config.decoderName());
  if (!config.inputBindings().empty()) {
    return std::format("{} <- {}", decoder, bindingLabel(config.inputBindings().begin()->second, configs, registry));
  }
  return config.id() == config.decoderName()
             ? decoder
             : std::format("{} ({})", decoder, displayInstanceName(config, registry));
}

}
