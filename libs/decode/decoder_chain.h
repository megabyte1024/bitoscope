/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "annotation_budget.h"
#include "decoder.h"
#include "decoder_registry.h"
#include "setting_refusal.h"
#include "spec_text.h"

namespace bitoscope::decode {

struct ChainBinding {
  std::string input;
  std::size_t from = 0;
  std::string output;
  bool operator==(const ChainBinding&) const = default;
};

struct ChainInstance {
  std::string spec;
  std::string id;
  std::unique_ptr<Decoder> decoder;
  std::vector<ChainBinding> inputs;
  std::vector<std::string> wanted;
  std::vector<RowSource> derived_rows{};
};

struct ChainPlan {
  std::vector<ChainInstance> instances;
};

struct ChainRefusal {
  enum class Kind : uint8_t { Setting, IdTaken, IdOfSeveral, NoOutputNamed, ReadsLaterDecoder };

  std::size_t decoder = 0;
  Kind kind = Kind::Setting;
  std::string why{};
  std::vector<SettingField> fields{};
  std::string given{};
  std::vector<std::size_t> others{};
};

std::vector<SettingField> fieldsNamedIn(std::string_view words, const Decoder& decoder);

std::expected<ChainPlan, ChainRefusal> planDecoders(std::span<const DecoderSpec> specs, const DecoderRegistry& registry,
                                                    std::span<const CapturedChannel> captured,
                                                    const CaptureFacts& facts);

std::expected<ChainPlan, std::string> planChain(std::span<const std::string> specs, const DecoderRegistry& registry,
                                                std::span<const CapturedChannel> captured, const CaptureFacts& facts);

bool isValidDecoderId(std::string_view id);

using ChainOutcome = std::expected<void, std::string>;

ChainOutcome withThrownAsOutcome(const std::function<ChainOutcome()>& run);

struct ChainRunHooks {
  std::function<ChainOutcome(std::size_t instance, Decoder& decoder, const Reading& reading, AnnotationSink& sink,
                             StreamOutputs* outputs)>
      decode;
  std::function<ChainOutcome(std::size_t instance)> before_instance;
  std::function<void(std::size_t instance, const ChainOutcome& outcome)> after_instance;
};

using SinkOfInstance = std::function<AnnotationSink&(std::size_t instance)>;
using MemoryOfInstance = std::function<AnnotationMemory&(std::size_t instance)>;

std::vector<ChainOutcome> runChain(ChainPlan& plan, const SignalView& view, const SinkOfInstance& sink_for,
                                   const MemoryOfInstance& memory_for, const ChainRunHooks& hooks = {});
std::vector<ChainOutcome> runChain(std::span<ChainInstance> instances, const SignalView& view,
                                   const SinkOfInstance& sink_for, const MemoryOfInstance& memory_for,
                                   const ChainRunHooks& hooks = {});

}
