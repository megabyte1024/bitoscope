/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <format>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "option_text.h"
#include "row_source.h"
#include "setting_refusal.h"
#include "spec_text.h"
#include "stream.h"

namespace bitoscope::decode {

inline constexpr uint32_t kMaxChannels = 32;

struct ChannelSpec {
  std::string name;
  std::string description;
  bool required = true;
  std::string display{};
};

enum class OptionType { Integer, String };

struct AllowedValue {
  std::string value;
  std::string display{};
  bool operator==(const AllowedValue&) const = default;
};

struct OptionSpec {
  std::string name;
  std::string description;
  OptionType type = OptionType::String;
  std::string default_value{};
  std::vector<AllowedValue> allowed_values{};
  std::optional<int64_t> min{};
  std::optional<int64_t> max{};
  std::vector<std::string> unsupported_values{};
  std::string display{};
};

struct Annotation {
  uint64_t begin = 0;
  uint64_t end = 0;
  uint32_t row = 0;
  uint32_t cls = 0;
  uint64_t value = 0;
  bool operator==(const Annotation&) const = default;
};

enum class ValueFormatKind { None, Hex, Address7, NOfM, Decimal, NOfMBytes, Bytes };

struct ValueFormat {
  ValueFormatKind kind = ValueFormatKind::None;
  uint32_t hex_min_digits = 0;
  std::string hex_digits_option{};
  bool bytes_are_text = false;
  bool operator==(const ValueFormat&) const = default;
};

enum class AnnotationRole : uint8_t { None, Data, Start, Stop, Ok, Error, Control, Address, Bit, Info };

struct AnnotationClass {
  uint32_t id = 0;
  std::string name;
  ValueFormat format{};
  AnnotationRole role = AnnotationRole::None;
  std::vector<uint32_t> rows{};
  bool operator==(const AnnotationClass&) const = default;
};

struct AnnotationRow {
  uint32_t id = 0;
  std::string name;
  std::string requires_channel{};
  bool told_late = false;
  bool operator==(const AnnotationRow&) const = default;
};

enum class EdgeKind { Rising, Falling, Any };

struct CaptureFacts {
  uint64_t sample_rate_milli_hz = 0;
  uint32_t channel_count = 0;
  uint64_t total_samples = 0;
  bool total_is_bound = false;
};

class SignalView;

class CaptureSamples {
 public:
  virtual ~CaptureSamples() = default;
  virtual CaptureFacts facts() const = 0;
  virtual const SignalView* signalView() const { return nullptr; }
};

class SignalView : public CaptureSamples {
 public:
  CaptureFacts facts() const override { return {sampleRateMilliHz(), channelCount(), sampleCount()}; }
  const SignalView* signalView() const override { return this; }

  virtual uint32_t channelCount() const = 0;
  virtual uint64_t sampleCount() const = 0;
  virtual uint64_t sampleRateMilliHz() const = 0;
  virtual bool level(uint32_t channel, uint64_t index) const = 0;
  virtual std::optional<uint64_t> nextEdgeBefore(uint32_t channel, uint64_t from, EdgeKind edge, uint64_t limit) const = 0;

  std::optional<uint64_t> nextEdge(uint32_t channel, uint64_t from, EdgeKind edge) const {
    return nextEdgeBefore(channel, from, edge, sampleCount());
  }

  virtual std::string readError() const { return {}; }
};

class AnnotationSink {
 public:
  virtual ~AnnotationSink() = default;
  virtual void add(std::span<const Annotation> batch) = 0;
  virtual bool takesBytes() const { return false; }
  virtual void addBytes(const Annotation& annotation, std::span<const uint8_t> bytes) {
    (void)annotation;
    (void)bytes;
  }
  virtual void settled(uint64_t) {}
};

using ChannelMap = std::map<std::string, uint32_t>;
using OptionMap = std::map<std::string, std::string>;

class Decoder;

struct BoundInput {
  std::string source;
  OutputSpec output;
  uint32_t width = 0;
  std::string width_note;
  const Decoder* from = nullptr;
};
using InputMap = std::map<std::string, BoundInput>;

struct StreamOutputs {
  StreamSink& sink;
  std::vector<std::string> wanted;
};

struct Reading {
  Reading(const CaptureSamples& of, StreamInputs* streams = nullptr) : samples(of), inputs(streams) {}

  const CaptureSamples& samples;
  StreamInputs* inputs;
};

struct JobWatch;

std::string displayOf(const Decoder& decoder);

enum class MixedDeclarations { Refused, Allowed };

std::expected<void, std::string> checkDeclaration(const Decoder& decoder,
                                                  MixedDeclarations mixed = MixedDeclarations::Refused);

enum class Reads { Samples, Streams, SamplesAndStreams };

class Decoder {
 public:
  virtual ~Decoder() = default;
  virtual std::string name() const = 0;
  virtual std::string display() const { return {}; }
  virtual std::vector<ChannelSpec> channels() const = 0;
  virtual std::vector<OptionSpec> options() const = 0;
  // IMPLEMENT: Option ids the reference decoder has and this one does not implement yet.
  // Naming one in -P is refused with "not supported yet", not with "has no option".
  virtual std::vector<std::string> unsupportedOptions() const { return {}; }
  // IMPLEMENT: Two channels of one decoder may not share a capture channel unless the decoder says so.
  virtual bool allowsSharedChannels() const { return false; }
  // IMPLEMENT: Every AnnotationClass this decoder can emit, declared up front like channels() and options().
  // decode() refuses an annotation whose cls is not one of these.
  virtual std::vector<AnnotationClass> annotationClasses() const = 0;
  // IMPLEMENT: The rows annotations are drawn in, in DISPLAY order (not id order). Empty, the default: none declared,
  // and a viewer shows one unnamed row per row id the decoder emits.
  virtual std::vector<AnnotationRow> rows() const { return {}; }
  // IMPLEMENT: Rows whose content comes from another row's words (row_source.h). Empty, the default: none.
  virtual std::vector<RowSource> rowSources() const { return {}; }
  // IMPLEMENT: The streams this decoder writes and reads. A decoder declares channels, inputs or both; reads() says which.
  virtual std::vector<OutputSpec> outputs() const { return {}; }
  virtual std::vector<InputSpec> inputs() const { return {}; }
  // IMPLEMENT: The lower decoders this one is designed for, as decoder ids ("spi", "qspi"). Empty, the default, fits any.
  // An id no installed decoder has is allowed.
  virtual std::vector<std::string> protocols() const { return {}; }

  Reads reads() const {
    if (inputs().empty()) return Reads::Samples;
    return channels().empty() ? Reads::Streams : Reads::SamplesAndStreams;
  }

  const OptionMap& resolvedOptions() const { return resolved_; }

  const ChannelMap& boundChannels() const { return bound_; }

  const InputMap& boundInputs() const { return bound_inputs_; }

  bool isConfigured() const { return configured_; }

  std::expected<void, std::string> configure(const ChannelMap& channels, const OptionMap& options,
                                             const InputMap& inputs = {}) {
    if (auto taken = takeSettings(channels, options, inputs); !taken) {
      return std::unexpected(std::move(taken.error().why));
    }
    return {};
  }

  std::expected<void, SettingRefusal> takeSettings(const ChannelMap& channels, const OptionMap& options,
                                                   const InputMap& inputs = {}) {
    const auto refused = [](std::string why, std::vector<SettingField> fields) {
      return std::unexpected(SettingRefusal{std::move(why), std::move(fields)});
    };
    if (auto r = checkDeclaration(*this, MixedDeclarations::Allowed); !r) return refused(std::move(r.error()), {});
    const std::vector<ChannelSpec> channel_specs = this->channels();
    const std::vector<OptionSpec> option_specs = this->options();

    for (const auto& [name, index] : channels) {
      if (!hasChannel(channel_specs, name)) {
        return refused(std::format("decoder '{}' has no channel '{}'", this->name(), name),
                       {{SettingKind::Channel, name}});
      }
      if (index >= kMaxChannels) {
        return refused(std::format("channel '{}' is bound to {}, capture has at most {} channels", name, index,
                                   kMaxChannels),
                       {{SettingKind::Channel, name}});
      }
    }
    for (const ChannelSpec& spec : channel_specs) {
      if (spec.required && !channels.contains(spec.name)) {
        return refused(std::format("channel '{}' is required by decoder '{}'", spec.name, this->name()),
                       {{SettingKind::Channel, spec.name}});
      }
    }
    if (!allowsSharedChannels()) {
      for (auto a = channels.begin(); a != channels.end(); ++a) {
        for (auto b = std::next(a); b != channels.end(); ++b) {
          if (a->second == b->second) {
            return refused(std::format("channels '{}' and '{}' are both bound to channel {}", a->first, b->first,
                                       a->second),
                           {{SettingKind::Channel, a->first}, {SettingKind::Channel, b->first}});
          }
        }
      }
    }

    const std::vector<InputSpec> input_specs = this->inputs();
    for (const auto& [name, bound] : inputs) {
      const auto spec = std::find_if(input_specs.begin(), input_specs.end(),
                                     [&](const InputSpec& s) { return s.name == name; });
      if (spec == input_specs.end()) {
        return refused(std::format("decoder '{}' has no input '{}'", this->name(), name),
                       {{SettingKind::Input, name}});
      }
      if (auto r = checkBinding(displayOf(*this), *spec, bound.source, bound.output, bound.width, bound.width_note);
          !r) {
        return refused(std::move(r.error()), {{SettingKind::Input, name}});
      }
    }
    for (const InputSpec& spec : input_specs) {
      if (spec.required && !inputs.contains(spec.name)) {
        return refused(std::format("input '{}' is required by decoder '{}'", spec.name, this->name()),
                       {{SettingKind::Input, spec.name}});
      }
    }

    OptionMap resolved;
    for (const OptionSpec& spec : option_specs) resolved[spec.name] = spec.default_value;
    for (const auto& [name, value] : options) {
      const auto spec = std::find_if(option_specs.begin(), option_specs.end(),
                                     [&](const OptionSpec& s) { return s.name == name; });
      if (spec == option_specs.end()) {
        const std::vector<std::string> missing = unsupportedOptions();
        if (std::find(missing.begin(), missing.end(), name) != missing.end()) {
          return refused(std::format("decoder '{}': option '{}' is not supported yet", this->name(), name),
                         {{SettingKind::Option, name}});
        }
        return refused(std::format("decoder '{}' has no option '{}'", this->name(), name),
                       {{SettingKind::Option, name}});
      }
      auto accepted = acceptedOptionText(*spec, value);
      if (!accepted) return refused(std::move(accepted.error()), {{SettingKind::Option, name}});
      resolved[name] = std::move(*accepted);
    }

    bound_ = channels;
    bound_inputs_ = inputs;
    resolved_ = std::move(resolved);
    configured_ = true;
    return {};
  }

  std::expected<void, std::string> checkCapture(const CaptureFacts& facts) {
    if (auto r = checkOwnRules(facts); !r) return r;
    return askAboutCapture(facts);
  }

  // IMPLEMENT: Who runs the decoder watches it and may stop it. Nothing, the default, fits a decoder that ends soon.
  virtual void watchJob(const JobWatch&) {}

  std::expected<void, std::string> decode(const Reading& reading, AnnotationSink& sink,
                                          StreamOutputs* outputs = nullptr) {
    const CaptureFacts facts = reading.samples.facts();
    if (auto r = refuseBound(facts); !r) return r;
    if (auto r = checkOwnRules(facts); !r) return r;
    if (auto r = checkInputsGiven(reading.inputs); !r) return r;
    OutputsScope scope(*this);
    if (auto r = openOutputs(outputs, facts.total_samples); !r) return r;
    live_.inputs = reading.inputs;
    live_.facts = facts;
    GuardedSink guard(sink, facts.total_samples, annotationClasses());
    auto ran = run(reading, guard);
    const std::string stream_error = scope.close();
    if (const SignalView* view = reading.samples.signalView(); view != nullptr && !view->readError().empty()) {
      return std::unexpected(std::format("decoder '{}': {}", name(), view->readError()));
    }
    return finish(ran, guard, stream_error);
  }

  uint32_t resolvedWidth(const OutputSpec& output) const {
    if (output.width_option.empty()) return output.width;
    return static_cast<uint32_t>(optionInt(output.width_option));
  }
  std::string widthNote(const OutputSpec& output) const {
    if (output.width_option.empty()) return {};
    return std::format("{}={}", output.width_option, optionString(output.width_option));
  }
  bool outputAvailable(const OutputSpec& output) const {
    return output.requires_channel.empty() || bound_.contains(output.requires_channel);
  }

 protected:
  // IMPLEMENT: A decoder's own refusals that depend on the capture (a sample rate too low for its baud
  // rate, "one of these channels is needed"). Called through checkCapture(), never directly.
  virtual std::expected<void, std::string> checkCaptureFacts(const CaptureFacts&) const { return {}; }

  virtual std::expected<void, std::string> askAboutCapture(const CaptureFacts&) { return {}; }

  // IMPLEMENT: The decoder's work: it reads reading.samples, its bound streams (input()), or both. A sample source without
  // signalView() is a capture that is still being made.
  virtual std::expected<void, std::string> run(const Reading&, AnnotationSink&) {
    return std::unexpected(std::format("decoder '{}' does not decode", name()));
  }

  StreamWriter* output(std::string_view name) {
    for (std::size_t i = 0; i < live_.output_names.size(); ++i) {
      if (live_.output_names[i] == name) return live_.writers[i].get();
    }
    return nullptr;
  }
  StreamInput* input(std::string_view name) {
    if (live_.inputs == nullptr) return nullptr;
    if (!bound_inputs_.contains(std::string(name))) return nullptr;
    const auto it = live_.inputs->find(std::string(name));
    return it == live_.inputs->end() ? nullptr : it->second;
  }
  uint64_t captureSamples() const { return live_.facts.total_samples; }
  const CaptureFacts& captureFacts() const { return live_.facts; }

  std::optional<uint32_t> channel(std::string_view name) const {
    const auto it = bound_.find(std::string(name));
    if (it == bound_.end()) return std::nullopt;
    return it->second;
  }
  int64_t optionInt(std::string_view name) const {
    const auto it = resolved_.find(std::string(name));
    return it == resolved_.end() ? 0 : std::strtoll(it->second.c_str(), nullptr, 10);
  }
  std::string_view optionString(std::string_view name) const {
    const auto it = resolved_.find(std::string(name));
    return it == resolved_.end() ? std::string_view() : std::string_view(it->second);
  }

 private:
  std::expected<void, std::string> checkOwnRules(const CaptureFacts& facts) const {
    if (!configured_) {
      return std::unexpected(std::format("decoder '{}' is not configured", name()));
    }
    for (const auto& [channel_name, index] : bound_) {
      if (index >= facts.channel_count) {
        return std::unexpected(std::format("channel '{}' is bound to {}, capture has {} channels",
                                           channel_name, index, facts.channel_count));
      }
    }
    return checkCaptureFacts(facts);
  }

  std::expected<void, std::string> refuseBound(const CaptureFacts& facts) const {
    if (!facts.total_is_bound || reads() == Reads::Samples) return {};
    return std::unexpected(std::format("decoder '{}' {}", name(), kStreamsNeedFinalLength));
  }

  std::expected<void, std::string> checkInputsGiven(const StreamInputs* inputs) const {
    for (const auto& [bound, fed_by] : bound_inputs_) {
      if (inputs == nullptr || !inputs->contains(bound) || inputs->at(bound) == nullptr) {
        return std::unexpected(std::format("decoder '{}': input '{}' was given no stream", name(), bound));
      }
    }
    return {};
  }

  std::expected<void, std::string> openOutputs(StreamOutputs* outputs, uint64_t sample_count) {
    const std::vector<OutputSpec> specs = this->outputs();
    live_.output_names.clear();
    for (const OutputSpec& spec : specs) live_.output_names.push_back(spec.name);
    live_.writers.clear();
    live_.writers.resize(specs.size());
    if (outputs == nullptr) return {};
    std::vector<GuardedOutput> guarded;
    for (const OutputSpec& spec : specs) guarded.push_back({spec.name, spec.type, resolvedWidth(spec), false});
    for (const std::string& wanted : outputs->wanted) {
      const auto it = std::find(live_.output_names.begin(), live_.output_names.end(), wanted);
      if (it == live_.output_names.end()) {
        return std::unexpected(std::format("decoder '{}' has no output '{}'", name(), wanted));
      }
      const auto index = static_cast<std::size_t>(it - live_.output_names.begin());
      if (!outputAvailable(specs[index])) {
        return std::unexpected(std::format("{}'s output '{}' needs its channel '{}' bound", displayOf(*this),
                                           wanted, specs[index].requires_channel));
      }
      guarded[index].wanted = true;
    }
    live_.guard = std::make_unique<GuardedStreamSink>(outputs->sink, sample_count, std::move(guarded));
    for (std::size_t i = 0; i < specs.size(); ++i) {
      if (std::find(outputs->wanted.begin(), outputs->wanted.end(), specs[i].name) != outputs->wanted.end()) {
        live_.writers[i] = std::make_unique<StreamWriter>(*live_.guard, static_cast<uint32_t>(i));
      }
    }
    return {};
  }

  class OutputsScope {
   public:
    explicit OutputsScope(Decoder& d) : d_(d) {}
    ~OutputsScope() {
      for (auto& w : d_.live_.writers) {
        if (w) w->discard();
      }
      reset();
    }
    OutputsScope(const OutputsScope&) = delete;
    OutputsScope& operator=(const OutputsScope&) = delete;
    std::string close() {
      for (auto& w : d_.live_.writers) {
        if (w) w->flush();
      }
      std::string error = d_.live_.guard ? d_.live_.guard->error() : std::string();
      reset();
      return error;
    }

   private:
    void reset() {
      d_.live_.writers.clear();
      d_.live_.guard.reset();
      d_.live_.inputs = nullptr;
      d_.live_.facts = {};
    }
    Decoder& d_;
  };

  template <typename Guard>
  std::expected<void, std::string> finish(const std::expected<void, std::string>& ran, const Guard& guard,
                                          const std::string& stream_error) const {
    if (!ran) return ran;
    if (!guard.error().empty()) {
      return std::unexpected(std::format("decoder '{}': {}", name(), guard.error()));
    }
    if (!stream_error.empty()) return std::unexpected(std::format("decoder '{}': {}", name(), stream_error));
    return {};
  }

  class GuardedSink final : public AnnotationSink {
   public:
    GuardedSink(AnnotationSink& out, uint64_t sample_count, std::vector<AnnotationClass> classes)
        : out_(out), sample_count_(sample_count), classes_(std::move(classes)) {}
    void add(std::span<const Annotation> batch) override {
      if (!error_.empty()) return;
      for (std::size_t i = 0; i < batch.size(); ++i) {
        error_ = problemWith(batch[i]);
        if (!error_.empty()) {
          out_.add(batch.subspan(0, i));
          return;
        }
      }
      out_.add(batch);
    }
    bool takesBytes() const override { return out_.takesBytes(); }
    void addBytes(const Annotation& annotation, std::span<const uint8_t> bytes) override {
      if (!error_.empty()) return;
      error_ = problemWith(annotation);
      if (error_.empty() && !classShowsBytes(annotation.cls)) {
        error_ = std::format("annotation cls {} [{}, {}) carries bytes, but its class does not show bytes",
                             annotation.cls, annotation.begin, annotation.end);
      }
      if (error_.empty()) out_.addBytes(annotation, bytes);
    }
    void settled(uint64_t watermark) override {
      if (error_.empty()) out_.settled(watermark);
    }
    const std::string& error() const { return error_; }

   private:
    std::string problemWith(const Annotation& a) const {
      if (a.begin >= a.end || a.end > sample_count_) {
        return std::format("annotation cls {} [{}, {}) is not inside capture's {} samples", a.cls, a.begin, a.end,
                           sample_count_);
      }
      if (!declared(a.cls)) {
        return std::format("annotation cls {} [{}, {}) is not class this decoder declared", a.cls, a.begin, a.end);
      }
      return {};
    }
    bool declared(uint32_t cls) const {
      return std::any_of(classes_.begin(), classes_.end(),
                         [&](const AnnotationClass& c) { return c.id == cls; });
    }
    bool classShowsBytes(uint32_t cls) const {
      return std::any_of(classes_.begin(), classes_.end(), [&](const AnnotationClass& c) {
        return c.id == cls && c.format.kind == ValueFormatKind::Bytes;
      });
    }

    AnnotationSink& out_;
    uint64_t sample_count_;
    std::vector<AnnotationClass> classes_;
    std::string error_;
  };

  static bool hasChannel(const std::vector<ChannelSpec>& specs, const std::string& name) {
    return std::any_of(specs.begin(), specs.end(), [&](const ChannelSpec& s) { return s.name == name; });
  }

  bool configured_ = false;
  ChannelMap bound_;
  InputMap bound_inputs_;
  OptionMap resolved_;
  struct LiveStreams {
    LiveStreams() = default;
    LiveStreams(const LiveStreams&) {}
    LiveStreams& operator=(const LiveStreams&) { return *this; }
    std::vector<std::string> output_names;
    std::vector<std::unique_ptr<StreamWriter>> writers;
    std::unique_ptr<GuardedStreamSink> guard;
    StreamInputs* inputs = nullptr;
    CaptureFacts facts;
  } live_;
};

inline std::expected<void, std::string> checkDeclaration(const Decoder& decoder, MixedDeclarations mixed) {
  const std::string name = decoder.name();
  const std::vector<ChannelSpec> channels = decoder.channels();
  const std::vector<InputSpec> inputs = decoder.inputs();
  const std::vector<OptionSpec> options = decoder.options();
  if (!fitsSpecValue(name)) {
    return std::unexpected(std::format("decoder '{}': its name may not have space, comma or colon", name));
  }
  if (mixed == MixedDeclarations::Refused && !channels.empty() && !inputs.empty()) {
    return std::unexpected(
        std::format("decoder '{}' declares both channels and inputs; decoder reads samples or streams", name));
  }

  struct Named {
    std::string_view name;
    std::string_view kind;
  };
  std::vector<Named> names;
  for (const ChannelSpec& c : channels) names.push_back({c.name, "channel"});
  for (const InputSpec& i : inputs) names.push_back({i.name, "input"});
  for (const OptionSpec& o : options) names.push_back({o.name, "option"});
  for (std::size_t i = 0; i < names.size(); ++i) {
    if (names[i].name == "id") {
      return std::unexpected(std::format("decoder '{}': {} name 'id' is reserved", name, names[i].kind));
    }
    if (!fitsSpecKey(names[i].name)) {
      return std::unexpected(std::format("decoder '{}': {} name '{}' may not have space, comma, colon or '='", name,
                                         names[i].kind, names[i].name));
    }
    for (std::size_t j = 0; j < i; ++j) {
      if (names[j].name == names[i].name) {
        return std::unexpected(std::format("decoder '{}' uses name '{}' twice ({} and {})", name, names[i].name,
                                           names[j].kind, names[i].kind));
      }
    }
  }

  for (const OptionSpec& option : options) {
    const auto unwritable = std::ranges::find_if_not(option.allowed_values, fitsSpecValue, &AllowedValue::value);
    if (unwritable != option.allowed_values.end()) {
      return std::unexpected(std::format("decoder '{}': value '{}' of option '{}' may not have space, comma or colon",
                                         name, unwritable->value, option.name));
    }
  }

  const std::vector<OutputSpec> outputs = decoder.outputs();
  for (std::size_t i = 0; i < outputs.size(); ++i) {
    const OutputSpec& out = outputs[i];
    if (!fitsSpecValue(out.name)) {
      return std::unexpected(
          std::format("decoder '{}': output name '{}' may not have space, comma or colon", name, out.name));
    }
    for (std::size_t j = 0; j < i; ++j) {
      if (outputs[j].name == out.name) {
        return std::unexpected(std::format("decoder '{}' declares output '{}' twice", name, out.name));
      }
    }
    if (out.width_option.empty()) {
      if (out.width < 1 || out.width > 32) {
        return std::unexpected(std::format(
            "decoder '{}': output '{}' needs width of 1 to 32 or Integer option that sets it", name, out.name));
      }
    } else if (std::none_of(options.begin(), options.end(), [&](const OptionSpec& o) {
                 return o.name == out.width_option && o.type == OptionType::Integer;
               })) {
      return std::unexpected(std::format("decoder '{}': output '{}' takes its width from '{}', which is not "
                                         "Integer option",
                                         name, out.name, out.width_option));
    }
    if (!out.requires_channel.empty() &&
        std::none_of(channels.begin(), channels.end(),
                     [&](const ChannelSpec& c) { return c.name == out.requires_channel; })) {
      return std::unexpected(std::format("decoder '{}': output '{}' needs channel '{}', which it does not have", name,
                                         out.name, out.requires_channel));
    }
    if (out.carries && out.carries_input) {
      return std::unexpected(std::format(
          "decoder '{}': output '{}' declares both protocol it carries and input it passes through", name, out.name));
    }
    if (out.carries && out.carries->empty()) {
      return std::unexpected(std::format("decoder '{}': output '{}' carries protocol with no name", name, out.name));
    }
    if (out.carries_input) {
      if (out.carries_input->empty()) {
        return std::unexpected(
            std::format("decoder '{}': output '{}' passes through input with no name", name, out.name));
      }
      if (std::none_of(inputs.begin(), inputs.end(),
                       [&](const InputSpec& i) { return i.name == *out.carries_input; })) {
        return std::unexpected(std::format("decoder '{}': output '{}' passes through input '{}', which it does not have",
                                           name, out.name, *out.carries_input));
      }
    }
  }
  return checkRowSources(decoder);
}

}
