/*
 * SPDX-License-Identifier: MIT
 */

#include "chain_stepper.h"

#include <algorithm>
#include <exception>
#include <format>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <utility>

namespace bitoscope::decode {

namespace {

class StreamCollector final : public StreamSink {
 public:
  StreamCollector(std::vector<std::string> names, std::vector<HeldItems*> targets, AnnotationMemory& memory)
      : names_(std::move(names)), targets_(std::move(targets)), memory_(memory) {}

  void add(uint32_t output, std::span<const StreamItem> batch) override {
    if (!out_of_memory_.empty() || output >= targets_.size() || targets_[output] == nullptr) return;
    bool held = false;
    try {
      held = targets_[output]->add(batch, memory_);
    } catch (const std::bad_alloc&) {
    }
    if (held) return;
    out_of_memory_ = names_[output];
    for (HeldItems* target : targets_) {
      if (target != nullptr) target->freeInto(memory_);
    }
  }
  const std::string& outOfMemory() const { return out_of_memory_; }

 private:
  std::vector<std::string> names_;
  std::vector<HeldItems*> targets_;
  AnnotationMemory& memory_;
  std::string out_of_memory_;
};

std::size_t wantedIndex(const ChainInstance& instance, std::string_view output) {
  const auto it = std::find(instance.wanted.begin(), instance.wanted.end(), output);
  return static_cast<std::size_t>(it - instance.wanted.begin());
}

ChainOutcome outOfMemory(const std::string& id) {
  try {
    return std::unexpected(std::format("decoder '{}': out of memory", id));
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::string("out of memory"));
  }
}

ChainOutcome copyOutcome(ChainOutcome& outcome, const std::string& id) {
  try {
    return outcome;
  } catch (const std::bad_alloc&) {
  }
  outcome = outOfMemory(id);
  try {
    return outcome;
  } catch (const std::bad_alloc&) {
  }
  constexpr std::string_view kText = "out of memory";
  static_assert(kText.size() <= std::string().capacity(), "copy of text stored in place cannot throw");
  outcome = std::unexpected(std::string(kText));
  return outcome;
}

}

ChainStepper::ChainStepper(std::span<ChainInstance> instances, const CaptureSamples& samples, SinkOfInstance sink_for,
                           MemoryOfInstance memory_for, ChainRunHooks hooks)
    : ChainStepper(
          instances, [&samples](std::size_t) -> const CaptureSamples& { return samples; }, std::move(sink_for),
          std::move(memory_for), std::move(hooks)) {}

ChainStepper::ChainStepper(std::span<ChainInstance> instances,
                           std::function<const CaptureSamples&(std::size_t)> samples_for, SinkOfInstance sink_for,
                           MemoryOfInstance memory_for, ChainRunHooks hooks)
    : instances_(instances),
      samples_for_(std::move(samples_for)),
      sink_for_(std::move(sink_for)),
      memory_for_(std::move(memory_for)),
      hooks_(std::move(hooks)),
      streams_(instances.size()),
      phase_(instances.size(), Phase::NotStarted),
      outcomes_(instances.size()),
      readers_left_(instances.size()) {
  for (std::size_t i = 0; i < instances_.size(); ++i) {
    streams_[i].resize(instances_[i].wanted.size());
    readers_left_[i].assign(instances_[i].wanted.size(), 0);
  }
  for (std::size_t i = 0; i < instances_.size(); ++i) {
    for (const ChainBinding& b : instances_[i].inputs) {
      ++readers_left_[b.from][wantedIndex(instances_[b.from], b.output)];
    }
  }
}

std::size_t ChainStepper::size() const { return instances_.size(); }

bool ChainStepper::inputsEndedLocked(std::size_t instance) const {
  const std::vector<ChainBinding>& inputs = instances_[instance].inputs;
  return std::all_of(inputs.begin(), inputs.end(),
                     [this](const ChainBinding& b) { return phase_[b.from] == Phase::Ended; });
}

const ChainBinding* ChainStepper::failedInputLocked(std::size_t instance) const {
  for (const ChainBinding& b : instances_[instance].inputs) {
    if (!outcomes_[b.from].has_value()) return &b;
  }
  return nullptr;
}

std::vector<std::size_t> ChainStepper::ready() const {
  const std::lock_guard<std::mutex> lock(mutex_);
  std::vector<std::size_t> out;
  for (std::size_t i = 0; i < phase_.size(); ++i) {
    if (phase_[i] == Phase::NotStarted && inputsEndedLocked(i) && failedInputLocked(i) == nullptr) out.push_back(i);
  }
  return out;
}

std::optional<ChainStep> ChainStepper::take() {
  const std::lock_guard<std::mutex> lock(mutex_);
  for (std::size_t i = 0; i < phase_.size(); ++i) {
    if (phase_[i] != Phase::NotStarted || !inputsEndedLocked(i)) continue;
    phase_[i] = Phase::Taken;
    return ChainStep{i, failedInputLocked(i) == nullptr};
  }
  return std::nullopt;
}

std::expected<ChainOutcome, ChainStepRefusal> ChainStepper::run(std::size_t i) {
  const ChainBinding* failed = nullptr;
  {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (i >= phase_.size()) return std::unexpected(ChainStepRefusal::NoSuchInstance);
    if (phase_[i] == Phase::Running) return std::unexpected(ChainStepRefusal::Running);
    if (phase_[i] == Phase::Ended) return std::unexpected(ChainStepRefusal::Ended);
    if (phase_[i] == Phase::NotStarted && !inputsEndedLocked(i)) return std::unexpected(ChainStepRefusal::Waiting);
    phase_[i] = Phase::Running;
    failed = failedInputLocked(i);
  }

  const ChainInstance& own = instances_[i];
  ChainOutcome outcome;
  if (failed != nullptr) {
    const std::string& from = instances_[failed->from].id;
    try {
      outcome = std::unexpected(std::format("input '{}' ({}.{}) is not available: decoder '{}' failed", failed->input,
                                            from, failed->output, from));
    } catch (const std::bad_alloc&) {
      outcome = outOfMemory(own.id);
    }
  } else if (ChainOutcome go = hooks_.before_instance ? hooks_.before_instance(i) : ChainOutcome{}; !go) {
    outcome = std::move(go);
  } else {
    outcome = decode(i);
  }

  if (!outcome) {
    for (HeldItems& items : streams_[i]) items.freeInto(memory_for_(i));
  }
  for (const ChainBinding& b : own.inputs) {
    if (!endReading(b)) continue;
    streams_[b.from][wantedIndex(instances_[b.from], b.output)].freeInto(memory_for_(b.from));
  }
  if (hooks_.after_instance) hooks_.after_instance(i, outcome);

  ChainOutcome kept = copyOutcome(outcome, own.id);
  {
    const std::lock_guard<std::mutex> lock(mutex_);
    outcomes_[i] = std::move(kept);
    phase_[i] = Phase::Ended;
    ++ended_;
  }
  return outcome;
}

bool ChainStepper::endReading(const ChainBinding& input) {
  const std::lock_guard<std::mutex> lock(mutex_);
  return --readers_left_[input.from][wantedIndex(instances_[input.from], input.output)] == 0;
}

ChainOutcome ChainStepper::decode(std::size_t i) {
  ChainInstance& instance = instances_[i];
  Decoder& decoder = *instance.decoder;
  AnnotationSink& sink = sink_for_(i);
  try {
    std::vector<OutputSpec> specs;
    try {
      specs = decoder.outputs();
    } catch (const std::bad_alloc&) {
      throw;
    } catch (const std::exception& e) {
      return std::unexpected(std::format("decoder '{}': declaration failed: {}", instance.id, e.what()));
    } catch (...) {
      return std::unexpected(std::format("decoder '{}': declaration failed: unknown exception", instance.id));
    }
    std::vector<std::string> names;
    std::vector<HeldItems*> targets(specs.size(), nullptr);
    for (std::size_t j = 0; j < specs.size(); ++j) {
      names.push_back(specs[j].name);
      const std::size_t k = wantedIndex(instance, specs[j].name);
      if (k < instance.wanted.size()) targets[j] = &streams_[i][k];
    }
    StreamCollector collector(std::move(names), std::move(targets), memory_for_(i));
    StreamOutputs outputs{collector, instance.wanted};
    StreamOutputs* const wanted = instance.wanted.empty() ? nullptr : &outputs;

    std::vector<std::unique_ptr<HeldItemsInput>> readers;
    StreamInputs inputs;
    for (const ChainBinding& b : instance.inputs) {
      const HeldItems& items = streams_[b.from][wantedIndex(instances_[b.from], b.output)];
      readers.push_back(std::make_unique<HeldItemsInput>(items));
      inputs[b.input] = readers.back().get();
    }
    const Reading reading(samples_for_(i), &inputs);
    const ChainOutcome ran = hooks_.decode ? hooks_.decode(i, decoder, reading, sink, wanted)
                                           : decoder.decode(reading, sink, wanted);
    if (!ran) return ran;
    if (!collector.outOfMemory().empty()) {
      return std::unexpected(
          std::format("decoder '{}': out of memory collecting its output '{}'", instance.id, collector.outOfMemory()));
    }
    return {};
  } catch (const std::bad_alloc&) {
    return outOfMemory(instance.id);
  }
}

std::optional<ChainOutcome> ChainStepper::outcome(std::size_t instance) const {
  const std::lock_guard<std::mutex> lock(mutex_);
  if (instance >= phase_.size() || phase_[instance] != Phase::Ended) return std::nullopt;
  return outcomes_[instance];
}

bool ChainStepper::finished() const {
  const std::lock_guard<std::mutex> lock(mutex_);
  return ended_ == phase_.size();
}

}
