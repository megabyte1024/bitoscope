/*
 * SPDX-License-Identifier: MIT
 */

#include "decoder_chain.h"

#include <algorithm>
#include <exception>
#include <format>
#include <new>
#include <utility>

#include "chain_inputs.h"
#include "chain_stepper.h"
#include "joined_text.h"

namespace bitoscope::decode {

using joined_text::joined;

namespace {

constexpr std::string_view kIdKey = "id";

std::string listPositions(const std::vector<std::size_t>& indices) {
  std::string out;
  for (std::size_t i = 0; i < indices.size(); ++i) {
    if (i > 0) out += i + 1 == indices.size() ? " and " : ", ";
    out += std::format("-P {}", indices[i] + 1);
  }
  return out;
}

struct Named {
  std::string id;
  bool explicit_id = false;
};

std::string commandLineText(const ChainRefusal& refusal) {
  switch (refusal.kind) {
    case ChainRefusal::Kind::Setting: return refusal.why;
    case ChainRefusal::Kind::IdTaken:
      return std::format("id '{}' is already given to {}", refusal.given, listPositions(refusal.others));
    case ChainRefusal::Kind::IdOfSeveral:
      return std::format("'{}' names {}; give one you mean id=", refusal.given, listPositions(refusal.others));
    case ChainRefusal::Kind::NoOutputNamed: {
      const std::string& input = refusal.fields.front().name;
      return std::format("input '{}' is given '{}'; write {}=ID.OUTPUT", input, refusal.given, input);
    }
    case ChainRefusal::Kind::ReadsLaterDecoder:
      return std::format("decoder '{}' is given after this one; input must come from earlier -P", refusal.given);
  }
  return refusal.why;
}

}

bool isValidDecoderId(std::string_view id) {
  if (id.empty()) return false;
  const auto letter = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; };
  if (!letter(id.front())) return false;
  return std::all_of(id.begin() + 1, id.end(),
                     [&](char c) { return letter(c) || (c >= '0' && c <= '9') || c == '-'; });
}

std::vector<SettingField> fieldsNamedIn(std::string_view words, const Decoder& decoder) {
  std::vector<SettingField> fields;
  const auto add = [&](SettingKind kind, std::string_view word, const auto& specs) {
    for (const auto& spec : specs) {
      if (words.contains(std::format("{} '{}'", word, spec.name))) fields.push_back({kind, spec.name});
    }
  };
  add(SettingKind::Channel, "channel", decoder.channels());
  add(SettingKind::Input, "input", decoder.inputs());
  add(SettingKind::Option, "option", decoder.options());
  return fields;
}

std::expected<ChainPlan, ChainRefusal> planDecoders(std::span<const DecoderSpec> specs, const DecoderRegistry& registry,
                                                    std::span<const CapturedChannel> captured,
                                                    const CaptureFacts& facts) {
  using Kind = ChainRefusal::Kind;
  const auto refuse = [](std::size_t decoder, std::string why, std::vector<SettingField> fields) {
    return std::unexpected(ChainRefusal{decoder, Kind::Setting, std::move(why), std::move(fields)});
  };
  const SettingField id_field{SettingKind::Id, std::string(kIdKey)};

  std::vector<Named> named;
  for (std::size_t i = 0; i < specs.size(); ++i) {
    Named decoder{specs[i].name};
    for (const auto& [key, value] : specs[i].settings) {
      if (key != kIdKey) continue;
      if (!isValidDecoderId(value)) {
        return refuse(i,
                      std::format("id '{}' is not valid: it starts with letter or '_' and has only letters, "
                                  "digits, '_' and '-'",
                                  value),
                      {id_field});
      }
      decoder = {value, true};
    }
    for (std::size_t j = 0; decoder.explicit_id && j < named.size(); ++j) {
      if (named[j].explicit_id && named[j].id == decoder.id) {
        return std::unexpected(ChainRefusal{i, Kind::IdTaken, {}, {id_field}, decoder.id, {j}});
      }
    }
    named.push_back(std::move(decoder));
  }

  ChainPlan plan;
  for (std::size_t i = 0; i < specs.size(); ++i) {
    const DecoderSpec& spec = specs[i];
    auto created = registry.create(spec.name);
    if (!created) return refuse(i, std::move(created.error()), {});
    std::unique_ptr<Decoder> decoder = std::move(*created);

    const std::vector<InputSpec> input_specs = decoder->inputs();
    InputMap inputs;
    std::vector<ChainBinding> bindings;
    for (const auto& [key, value] : spec.settings) {
      if (std::none_of(input_specs.begin(), input_specs.end(), [&](const InputSpec& s) { return s.name == key; })) {
        continue;
      }
      const SettingField field{SettingKind::Input, key};
      const std::size_t dot = value.find('.');
      if (dot == std::string::npos || dot == 0 || dot + 1 == value.size()) {
        return std::unexpected(ChainRefusal{i, Kind::NoOutputNamed, {}, {field}, value});
      }
      const std::string id = value.substr(0, dot);
      const std::string output = value.substr(dot + 1);

      std::vector<std::size_t> matches;
      for (std::size_t j = 0; j < named.size(); ++j) {
        if (named[j].id == id) matches.push_back(j);
      }
      if (matches.empty()) {
        std::vector<std::string> known;
        for (std::size_t j = 0; j < i; ++j) {
          if (std::find(known.begin(), known.end(), named[j].id) == known.end()) known.push_back(named[j].id);
        }
        const std::string listed = known.empty() ? "(none)" : joined(known);
        return refuse(i, std::format("unknown decoder id '{}'; known ids: {}", id, listed), {field});
      }
      if (matches.size() > 1) return std::unexpected(ChainRefusal{i, Kind::IdOfSeveral, {}, {field}, id, matches});
      const std::size_t from = matches.front();
      if (from == i) return refuse(i, std::format("decoder '{}' cannot read its own output", id), {field});
      if (from > i) return std::unexpected(ChainRefusal{i, Kind::ReadsLaterDecoder, {}, {field}, id, {from}});

      auto bound = readOutput(id, *plan.instances[from].decoder, output);
      if (!bound) return refuse(i, std::move(bound.error()), {field});
      inputs.emplace(key, std::move(*bound));
      bindings.push_back({key, from, output});
    }

    if (auto configured = configureFromSpec(*decoder, spec, captured, inputs); !configured) {
      return refuse(i, std::move(configured.error().why), std::move(configured.error().fields));
    }
    if (auto fits = checkInputsFit(*decoder, inputs, registry); !fits) {
      return refuse(i, std::move(fits.error().why), std::move(fits.error().fields));
    }
    if (auto fits = decoder->checkCapture(facts); !fits) {
      std::vector<SettingField> fields = fieldsNamedIn(fits.error(), *decoder);
      return refuse(i, std::move(fits.error()), std::move(fields));
    }

    plan.instances.push_back({specText(spec), named[i].id, std::move(decoder), std::move(bindings), {}});
  }

  setWanted(plan.instances);
  return plan;
}

std::expected<ChainPlan, std::string> planChain(std::span<const std::string> specs, const DecoderRegistry& registry,
                                                std::span<const CapturedChannel> captured, const CaptureFacts& facts) {
  const auto refused = [&](std::size_t decoder, std::string_view why) {
    return std::unexpected(std::format("-P '{}': {}", specs[decoder], why));
  };
  std::vector<DecoderSpec> parsed;
  for (std::size_t i = 0; i < specs.size(); ++i) {
    auto spec = parseDecoderSpec(specs[i]);
    if (!spec) return refused(i, spec.error());
    parsed.push_back(std::move(*spec));
  }
  auto plan = planDecoders(parsed, registry, captured, facts);
  if (!plan) return refused(plan.error().decoder, commandLineText(plan.error()));
  for (std::size_t i = 0; i < specs.size(); ++i) plan->instances[i].spec = specs[i];
  return std::move(*plan);
}

ChainOutcome withThrownAsOutcome(const std::function<ChainOutcome()>& run) {
  try {
    return run();
  } catch (const std::bad_alloc&) {
    throw;
  } catch (const std::exception& e) {
    return std::unexpected(std::format("decoder failed: {}", e.what()));
  } catch (...) {
    return std::unexpected(std::string("decoder failed with unknown error"));
  }
}

std::vector<ChainOutcome> runChain(std::span<ChainInstance> instances, const SignalView& view,
                                   const SinkOfInstance& sink_for, const MemoryOfInstance& memory_for,
                                   const ChainRunHooks& hooks) {
  ChainStepper stepper(instances, view, sink_for, memory_for, hooks);
  std::vector<ChainOutcome> outcomes;
  outcomes.reserve(instances.size());
  for (std::size_t i = 0; i < instances.size(); ++i) {
    auto stepped = stepper.run(i);
    outcomes.push_back(stepped ? std::move(*stepped)
                               : ChainOutcome(std::unexpected(std::format(
                                     "decoder '{}' was not run: its input does not come from earlier decoder",
                                     instances[i].id))));
  }
  return outcomes;
}

std::vector<ChainOutcome> runChain(ChainPlan& plan, const SignalView& view, const SinkOfInstance& sink_for,
                                   const MemoryOfInstance& memory_for, const ChainRunHooks& hooks) {
  return runChain(std::span<ChainInstance>(plan.instances), view, sink_for, memory_for, hooks);
}

}
