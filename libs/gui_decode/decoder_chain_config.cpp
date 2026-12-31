/*
 * SPDX-License-Identifier: MIT
 */

#include "decoder_chain_config.h"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>

#include "decoder_labels.h"
#include "derivation_context.h"
#include "protocol_fit.h"
#include "stream.h"

namespace bitoscope::gui_decode {

namespace decode = bitoscope::decode;

namespace {

std::string bindingId(const std::string& binding) { return binding.substr(0, binding.find('.')); }

std::optional<decode::SettingRefusal> unavailableInput(std::span<const DecoderConfig> configs, std::size_t index,
                                                       const decode::Decoder& decoder,
                                                       const std::function<bool(std::size_t)>& isValid) {
  for (const decode::InputSpec& spec : decoder.inputs()) {
    const std::optional<std::string> binding = configs[index].inputBinding(spec.name);
    if (!binding) continue;
    const std::string id = bindingId(*binding);
    bool named = false;
    bool namedValid = false;
    for (std::size_t j = 0; j < index; ++j) {
      if (configs[j].id() != id) continue;
      named = true;
      namedValid = namedValid || isValid(j);
    }
    if (named && !namedValid) {
      return decode::SettingRefusal{
          std::format("input '{}' ({}) is not available: decoder '{}' is not valid", spec.name, *binding, id),
          {{decode::SettingKind::Input, spec.name}}};
    }
  }
  return std::nullopt;
}

void followDecodersRead(std::span<DecoderConfig> configs, const decode::DecoderRegistry& registry) {
  for (std::size_t i = 0; i < configs.size(); ++i) {
    DecoderConfig& config = configs[i];
    if (config.hasErrors() && config.errorFrom() == ErrorFrom::OwnSettings) continue;
    auto decoder = registry.create(config.decoderName());
    if (!decoder) continue;
    const auto why = unavailableInput(configs, i, **decoder, [&](std::size_t j) { return !configs[j].hasErrors(); });
    if (why) {
      config.refuse(*why, ErrorFrom::DecoderItReads);
    } else if (config.errorFrom() == ErrorFrom::DecoderItReads) {
      config.clearErrors();
    }
  }
}

std::set<std::string> idsOfDecodersRead(const DecoderConfig& config, const decode::Decoder* decoder) {
  std::set<std::string> ids;
  if (decoder == nullptr) return ids;
  for (const decode::InputSpec& input : decoder->inputs()) {
    if (const auto binding = config.inputBinding(input.name)) ids.insert(bindingId(*binding));
  }
  return ids;
}

decode::SettingRefusal inWordsOfWindow(const decode::ChainRefusal& refusal, std::span<const std::size_t> planned,
                                       std::span<const DecoderConfig> configs,
                                       const decode::DecoderRegistry& registry) {
  using Kind = decode::ChainRefusal::Kind;
  const auto others = [&] {
    std::string names;
    for (const std::size_t other : refusal.others) {
      names += std::format("{}{}", names.empty() ? "" : " and ", decoderListName(configs, planned[other], registry));
    }
    return names;
  };
  switch (refusal.kind) {
    case Kind::Setting: return {refusal.why, refusal.fields};
    case Kind::IdTaken:
      return {std::format("id '{}' is already given to {}", refusal.given, others()), refusal.fields};
    case Kind::IdOfSeveral:
      return {std::format("'{}' names {}: give each its own name", refusal.given, others()), refusal.fields};
    case Kind::NoOutputNamed:
      return {std::format("'{}' names no output of decoder above", refusal.given), refusal.fields};
    case Kind::ReadsLaterDecoder:
      return {std::format("decoder '{}' is below this one: input must come from decoder above", refusal.given),
              refusal.fields};
  }
  return {refusal.why, refusal.fields};
}

std::vector<decode::CapturedChannel> channelsForPlan(std::span<const CapturedChannel> captured) {
  std::vector<decode::CapturedChannel> channels;
  channels.reserve(captured.size());
  for (const CapturedChannel& c : captured) channels.push_back({c.deviceChannel, c.name});
  return channels;
}

}

ValidatedChain validateAll(std::span<DecoderConfig> configs, const decode::DecoderRegistry& registry,
                           std::span<const CapturedChannel> captured, const decode::CaptureFacts& facts) {
  const std::vector<decode::CapturedChannel> channels = channelsForPlan(captured);

  ValidatedChain out;
  std::vector<decode::DecoderSpec> accepted;
  std::vector<bool> valid(configs.size(), false);
  for (std::size_t i = 0; i < configs.size(); ++i) {
    DecoderConfig& config = configs[i];
    auto created = registry.create(config.decoderName());
    const decode::Decoder* decoder = created ? created->get() : nullptr;

    if (decoder != nullptr) {
      if (const auto why = unavailableInput(configs, i, *decoder, [&](std::size_t j) { return valid[j]; })) {
        config.refuse(*why, ErrorFrom::DecoderItReads);
        continue;
      }
    }

    std::vector<decode::DecoderSpec> specs = accepted;
    specs.push_back(config.toSpec(decoder, configs));
    std::vector<std::size_t> planned = out.configIndices;
    planned.push_back(i);
    for (const std::string& id : idsOfDecodersRead(config, decoder)) {
      const auto named = std::ranges::find(configs, id, [](const DecoderConfig& c) -> const std::string& { return c.id(); });
      const auto at = static_cast<std::size_t>(named - configs.begin());
      if (named == configs.end() || at <= i) continue;
      specs.push_back({named->decoderName(), {{"id", id}}});
      planned.push_back(at);
    }
    auto plan = decode::planDecoders(specs, registry, channels, facts);
    if (!plan) {
      decode::SettingRefusal refusal = inWordsOfWindow(plan.error(), planned, configs, registry);
      if (plan.error().decoder != accepted.size()) refusal.fields.clear();
      config.refuse(refusal);
      continue;
    }
    if (config.errorFrom() == ErrorFrom::OwnSettings) config.clearErrors();
    valid[i] = true;
    accepted.push_back(std::move(specs[accepted.size()]));
    out.configIndices.push_back(i);
    out.plan = std::move(*plan);
  }
  followDecodersRead(configs, registry);
  return out;
}

ValidatedChain validateForRun(std::span<DecoderConfig> configs, const decode::DecoderRegistry& registry,
                              std::span<const CapturedChannel> captured, const decode::CaptureFacts& facts) {
  ValidatedChain chain = validateAll(configs, registry, captured, facts);
  std::vector<decode::DecoderSpec> specs;
  specs.reserve(chain.configIndices.size());
  bool forced = false;
  for (const std::size_t i : chain.configIndices) {
    auto created = registry.create(configs[i].decoderName());
    const decode::Decoder* decoder = created ? created->get() : nullptr;
    DecoderConfig run = configs[i];
    if (decoder != nullptr) {
      for (const std::string& option : derivedRowEnableOptions(*decoder)) {
        run.setOptionValue(option, "no");
        forced = true;
      }
    }
    specs.push_back(run.toSpec(decoder, configs));
  }
  if (!forced) return chain;
  auto planned = decode::planDecoders(specs, registry, channelsForPlan(captured), facts);
  if (planned) chain.plan = std::move(*planned);
  return chain;
}

std::vector<std::size_t> decoderAnswered(std::span<DecoderConfig> configs, std::size_t index,
                                         const std::optional<std::string>& refusal,
                                         const decode::DecoderRegistry& registry) {
  if (index >= configs.size()) return {};
  DecoderConfig& config = configs[index];
  if (!refusal) {
    config.clearErrors();
    followDecodersRead(configs, registry);
    return {};
  }
  auto decoder = registry.create(config.decoderName());
  if (!decoder) return {};
  config.refuse({*refusal, decode::fieldsNamedIn(*refusal, **decoder)}, ErrorFrom::Decoder);
  followDecodersRead(configs, registry);

  std::vector<std::size_t> refused{index};
  for (std::size_t i = index + 1; i < configs.size(); ++i) {
    if (!configs[i].hasErrors() || configs[i].errorFrom() != ErrorFrom::DecoderItReads) continue;
    const bool reads = std::ranges::any_of(configs[i].inputBindings(), [&](const auto& input) {
      return std::ranges::any_of(refused, [&](std::size_t r) { return configs[r].id() == bindingId(input.second); });
    });
    if (reads) refused.push_back(i);
  }
  return refused;
}

namespace {

void bindProducers(std::span<const DecoderConfig> configs, std::span<std::unique_ptr<decode::Decoder>> producers) {
  for (std::size_t j = 0; j < producers.size(); ++j) {
    if (!producers[j]) continue;
    decode::Decoder& decoder = *producers[j];
    decode::InputMap inputs;
    for (const auto& [name, binding] : configs[j].inputBindings()) {
      const std::string id = bindingId(binding);
      for (std::size_t k = 0; k < j; ++k) {
        if (configs[k].id() != id || !producers[k]) continue;
        const std::vector<decode::OutputSpec> outputs = producers[k]->outputs();
        if (binding.size() <= id.size()) break;
        const std::string outputName = binding.substr(id.size() + 1);
        const auto out = std::find_if(outputs.begin(), outputs.end(),
                                      [&](const decode::OutputSpec& o) { return o.name == outputName; });
        if (out == outputs.end()) break;
        inputs.emplace(name, decode::BoundInput{binding, *out, producers[k]->resolvedWidth(*out),
                                                producers[k]->widthNote(*out), producers[k].get()});
        break;
      }
    }
    decode::ChannelMap channels;
    for (const decode::ChannelSpec& spec : decoder.channels()) {
      if (const auto bound = configs[j].channelBinding(spec.name)) channels[spec.name] = *bound;
    }
    decode::OptionMap options;
    for (const decode::OptionSpec& spec : decoder.options()) {
      options[spec.name] = configs[j].optionValue(spec.name, spec);
    }
    (void)decoder.configure(channels, options, inputs);
  }
}

}

std::vector<BindingCandidate> bindingCandidates(std::span<const DecoderConfig> configs, std::size_t index,
                                                std::string_view inputName, const decode::DecoderRegistry& registry,
                                                Availability availability) {
  std::vector<BindingCandidate> out;
  if (index >= configs.size()) return out;
  auto reader = registry.create(configs[index].decoderName());
  if (!reader) return out;
  const std::vector<decode::InputSpec> inputs = (*reader)->inputs();
  const auto input = std::find_if(inputs.begin(), inputs.end(),
                                  [&](const decode::InputSpec& s) { return s.name == inputName; });
  if (input == inputs.end()) return out;

  std::vector<std::unique_ptr<decode::Decoder>> producers(index);
  bool passesThrough = false;
  for (std::size_t j = 0; j < index; ++j) {
    auto decoder = registry.create(configs[j].decoderName());
    if (!decoder) continue;
    for (const decode::OutputSpec& output : (*decoder)->outputs()) passesThrough = passesThrough || output.carries_input;
    producers[j] = std::move(*decoder);
  }
  if (passesThrough) bindProducers(configs, producers);

  for (std::size_t j = 0; j < index; ++j) {
    const DecoderConfig& source = configs[j];
    if (!producers[j]) continue;
    const decode::Decoder& decoder = *producers[j];
    const std::vector<decode::OptionSpec> options = decoder.options();
    for (const decode::OutputSpec& output : decoder.outputs()) {
      if (availability == Availability::ChannelsBound && !output.requires_channel.empty() &&
          !source.channelBinding(output.requires_channel)) {
        continue;
      }
      std::uint32_t width = output.width;
      std::string widthNote;
      if (!output.width_option.empty()) {
        const auto option = std::find_if(options.begin(), options.end(),
                                         [&](const decode::OptionSpec& o) { return o.name == output.width_option; });
        if (option == options.end()) continue;
        const std::string value = source.optionValue(option->name, *option);
        const auto [end, ec] = std::from_chars(value.data(), value.data() + value.size(), width);
        if (ec != std::errc() || end != value.data() + value.size()) continue;
        widthNote = std::format("{}={}", option->name, value);
      }
      const std::string binding = std::format("{}.{}", source.id(), output.name);
      if (!decode::checkBinding((*reader)->name(), *input, binding, output, width, widthNote)) continue;
      BindingCandidate candidate{j, source.id(), output.name, binding, decode::resolveOutputCarries(decoder, output),
                                 std::nullopt};
      if (candidate.carries && !decode::protocolAllows(**reader, *candidate.carries)) {
        if (auto fits = decode::checkProtocolFit(**reader, binding, decoder, output, registry); !fits) {
          candidate.notDesignedFor = std::move(fits.error());
        }
      }
      out.push_back(std::move(candidate));
    }
  }
  return out;
}

std::vector<BindingCandidate> dropdownCandidates(std::span<const DecoderConfig> configs, std::size_t index,
                                                 std::string_view inputName, const decode::DecoderRegistry& registry) {
  if (index >= configs.size()) return {};
  auto reader = registry.create(configs[index].decoderName());
  const bool designedFor = reader && !(*reader)->protocols().empty();
  return bindingCandidates(configs, index, inputName, registry,
                           designedFor ? Availability::Declared : Availability::ChannelsBound);
}

std::vector<std::size_t> laneOrder(std::span<const DecoderConfig> configs) {
  const std::size_t n = configs.size();
  std::vector<std::vector<std::size_t>> readers(n);
  std::vector<bool> root(n, true);
  for (std::size_t i = 0; i < n; ++i) {
    for (const auto& [input, binding] : configs[i].inputBindings()) {
      const std::string id = bindingId(binding);
      const auto lower = std::find_if(configs.begin(), configs.begin() + static_cast<std::ptrdiff_t>(i),
                                      [&](const DecoderConfig& c) { return c.id() == id; });
      if (lower == configs.begin() + static_cast<std::ptrdiff_t>(i)) continue;
      readers[static_cast<std::size_t>(lower - configs.begin())].push_back(i);
      root[i] = false;
      break;
    }
  }
  std::vector<std::size_t> order;
  order.reserve(n);
  std::vector<std::size_t> stack;
  for (std::size_t r = 0; r < n; ++r) {
    if (!root[r]) continue;
    stack.push_back(r);
    while (!stack.empty()) {
      const std::size_t at = stack.back();
      stack.pop_back();
      order.push_back(at);
      stack.insert(stack.end(), readers[at].rbegin(), readers[at].rend());
    }
  }
  return order;
}

DecoderReads decoderReads(std::span<const DecoderConfig> configs, std::size_t index) {
  DecoderReads reads;
  if (index >= configs.size()) return reads;
  reads.channels = configs[index].boundDeviceChannels();
  for (const auto& [input, binding] : configs[index].inputBindings()) {
    const std::string id = bindingId(binding);
    const auto above = configs.begin() + static_cast<std::ptrdiff_t>(index);
    const auto lower = std::find_if(configs.begin(), above, [&](const DecoderConfig& c) { return c.id() == id; });
    if (lower == above) continue;
    const std::size_t lowerIndex = static_cast<std::size_t>(lower - configs.begin());
    if (std::ranges::find(reads.decoders, lowerIndex) == reads.decoders.end()) reads.decoders.push_back(lowerIndex);
  }
  return reads;
}

std::expected<void, std::string> renameDecoder(std::span<DecoderConfig> configs, std::size_t index,
                                               std::string_view newId, const decode::DecoderRegistry& registry) {
  if (index >= configs.size()) {
    return std::unexpected(std::format("no decoder #{}: list holds {}", index, configs.size()));
  }
  const std::string oldId = configs[index].id();
  if (newId == oldId) return {};
  if (newId.empty()) return std::unexpected(std::string("id is empty"));
  if (!decode::isValidDecoderId(newId)) {
    return std::unexpected(std::format(
        "id '{}' is not valid: it starts with letter or '_' and has only letters, digits, '_' and '-'", newId));
  }
  for (std::size_t j = 0; j < configs.size(); ++j) {
    if (j != index && configs[j].id() == newId) {
      return std::unexpected(
          std::format("id '{}' is already given to {}", newId, decoderListName(configs, j, registry)));
    }
  }
  for (std::size_t j = 0; j < configs.size(); ++j) {
    if (j != index && !configs[j].idExplicit() && configs[j].decoderName() == newId) {
      return std::unexpected(std::format("id '{}' is default id of {}, which has no id of its own", newId,
                                         decoderListName(configs, j, registry)));
    }
  }
  struct Rewrite {
    std::size_t config;
    std::string input;
    std::string binding;
  };
  std::vector<Rewrite> rewrites;
  for (std::size_t k = 0; k < configs.size(); ++k) {
    for (const auto& [input, binding] : configs[k].inputBindings()) {
      if (bindingId(binding) != oldId) continue;
      rewrites.push_back({k, input, std::format("{}{}", newId, binding.substr(oldId.size()))});
    }
  }
  std::string id(newId);
  for (Rewrite& r : rewrites) configs[r.config].setInputBinding(r.input, std::move(r.binding));
  configs[index].setId(std::move(id));
  return {};
}

std::vector<std::pair<std::string, std::string>> decoderSetupOf(std::span<const DecoderConfig> configs,
                                                                const decode::DecoderRegistry& registry) {
  std::vector<std::pair<std::string, std::string>> out;
  for (const DecoderConfig& config : configs) {
    auto decoder = registry.create(config.decoderName());
    if (decoder) out.emplace_back(config.decoderName(), config.toSpecString(**decoder, configs));
  }
  return out;
}

}
