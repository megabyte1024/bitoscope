/*
 * SPDX-License-Identifier: MIT
 */

#include "plugin_decoder.h"

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <variant>

#include "lent_program.h"
#include "raw_buffer_signal_view.h"
#include "ring_feed.h"

namespace bitoscope::decoder_host {

namespace dec = ipc::decoder;

namespace {

dec::StreamType wireTypeOf(decode::StreamType type) {
  switch (type) {
    case decode::StreamType::Words: return dec::StreamType::words;
    case decode::StreamType::SpiTransfers: return dec::StreamType::spiTransfers;
    case decode::StreamType::Packets: return dec::StreamType::packets;
  }
  return dec::StreamType::unspecified;
}

const GrowingSamples* growingOf(const decode::CaptureSamples& samples) {
  return dynamic_cast<const GrowingSamples*>(&samples);
}

}

PluginDecoder::PluginDecoder(std::shared_ptr<DecoderPluginClient> client, dec::DecoderInfo info, PluginDecoderOptions options)
    : DeclaredDecoder(std::move(info)),
      client_(std::move(client)),
      plugin_{client_->name(), client_->info().pluginVersion},
      options_(std::move(options)) {}

PluginDecoder::PluginDecoder(std::shared_ptr<DecoderPluginPool> pool, dec::DecoderInfo info, PluginDecoderOptions options)
    : DeclaredDecoder(std::move(info)),
      pool_(std::move(pool)),
      plugin_{pool_->name(), pool_->info().pluginVersion},
      options_(std::move(options)) {}

PluginDecoder::PluginDecoder(PluginName plugin, dec::DecoderInfo info, PluginDecoderOptions options)
    : DeclaredDecoder(std::move(info)), plugin_(std::move(plugin)), options_(std::move(options)) {}

void PluginDecoder::watchJob(const decode::JobWatch& watch) {
  options_.job.cancel = watch.cancel;
  options_.job.cancel_grace = watch.cancel_grace;
  options_.job.most_waiting_bytes = watch.most_waiting_bytes;
  memory_ = watch.memory;
  end_program_ = watch.end_program;
  on_checked_ = watch.on_checked;
}

std::expected<std::unique_ptr<LentProgram>, std::string> PluginDecoder::borrowProgram() {
  if (!pool_) {
    if (!client_) return std::unexpected(std::format("decoder '{}' has no decoder plugin process", info().name));
    return std::make_unique<LentProgram>(*client_, DecoderPluginPool::Lease(), end_program_);
  }
  auto lease = pool_->take(end_program_);
  if (!lease) return std::unexpected(noProcessMessage(info().name, lease.error()));
  DecoderPluginClient& client = lease->client();
  return std::make_unique<LentProgram>(client, std::move(*lease), end_program_);
}

std::expected<SizedJob, JobError> PluginDecoder::askProgram(LentProgram& program, const decode::CaptureFacts& facts,
                                                             const GrowingCapture* growing) {
  window_warning_.reset();
  const dec::JobSetup setup = jobSetup(facts);
  auto answer = program.client().checkJob(setup);
  if (!answer) {
    if (answer.error().kind == JobFailure::NoAnswer) program.didNotAnswer();
    return std::unexpected(std::move(answer.error()));
  }
  const auto lines = static_cast<uint32_t>(setup.channels.size());
  const uint64_t look_ahead = lines == 0 ? 0 : (std::min)(answer->lookAheadSamples, facts.total_samples);
  SizedJob sized = growing != nullptr
                       ? runningCaptureJob(options_.job, look_ahead, growing->plan().samplesPerWindow(), lines)
                       : sizedFor(options_.job, look_ahead);
  window_warning_ = sized.warning;
  return sized;
}

std::expected<void, std::string> PluginDecoder::askAboutCapture(const decode::CaptureFacts& facts) {
  if (!pool_ && !client_) return {};
  auto program = borrowProgram();
  if (!program) return std::unexpected(std::move(program.error()));
  if (auto asked = askProgram(**program, facts); !asked) return std::unexpected(std::move(asked.error().message));
  return {};
}

capture::DecoderVersions savedVersionsOf(const decode::Decoder& decoder) {
  const auto* plugin = dynamic_cast<const PluginDecoder*>(&decoder);
  if (plugin == nullptr) return {};
  return capture::DecoderVersions{plugin->pluginVersion(), plugin->info().version};
}

std::optional<std::string> PluginDecoder::windowWarningText() const {
  if (!window_warning_) return std::nullopt;
  return std::format("decoder '{}': {}", info().name, window_warning_->text());
}

dec::JobSetup PluginDecoder::jobSetup(const decode::CaptureFacts& facts, std::vector<std::string> wanted) const {
  dec::JobSetup setup;
  setup.decoder = info().name;
  for (const dec::ChannelSpec& c : info().channels) {
    if (const auto position = channel(c.name)) setup.channels.push_back({c.name, *position});
  }
  for (const auto& [option, value] : resolvedOptions()) setup.options.push_back({option, value});
  setup.facts = {facts.sample_rate_milli_hz, facts.channel_count, facts.total_samples, facts.total_is_bound};
  setup.outputs = std::move(wanted);
  const decode::InputMap& bound = boundInputs();
  for (const dec::InputSpec& i : info().inputs) {
    const auto it = bound.find(i.name);
    if (it != bound.end()) setup.inputs.push_back({i.name, wireTypeOf(it->second.output.type), it->second.width});
  }
  return setup;
}

std::expected<void, std::string> PluginDecoder::checkCaptureFacts(const decode::CaptureFacts& facts) const {
  if (facts.sample_rate_milli_hz == 0) return std::unexpected("capture has no sample rate");
  return {};
}

namespace {

class AnnotationsOnward {
 public:
  AnnotationsOnward(decode::AnnotationSink& sink, std::vector<uint32_t> bytesClasses)
      : sink_(sink), bytesClasses_(std::move(bytesClasses)) {}
  AnnotationHandler handler() {
    return [this](std::span<const dec::Annotation> batch) {
      size_t n = 0;
      size_t used = 0;
      for (const dec::Annotation& a : batch) {
        const decode::Annotation annotation{a.begin, a.end, a.row, a.cls, a.value};
        if (!bytesClasses_.empty() && std::find(bytesClasses_.begin(), bytesClasses_.end(), a.cls) != bytesClasses_.end()) {
          if (n != 0) sink_.add(std::span<const decode::Annotation>(chunk_.data(), n));
          n = 0;
          sink_.addBytes(annotation, values_[used++]);
          continue;
        }
        chunk_[n++] = annotation;
        if (n == chunk_.size()) {
          sink_.add(std::span<const decode::Annotation>(chunk_.data(), n));
          n = 0;
        }
      }
      if (n != 0) sink_.add(std::span<const decode::Annotation>(chunk_.data(), n));
      values_ = {};
    };
  }
  ByteValuesHandler byteValuesHandler() {
    return [this](std::span<const std::vector<uint8_t>> values) { values_ = values; };
  }
  SettledHandler settledHandler() {
    return [this](uint64_t watermark) {
      if (watermark <= passed_) return;
      passed_ = watermark;
      sink_.settled(watermark);
    };
  }

 private:
  decode::AnnotationSink& sink_;
  std::vector<uint32_t> bytesClasses_;
  std::span<const std::vector<uint8_t>> values_;
  std::array<decode::Annotation, 256> chunk_{};
  uint64_t passed_ = 0;
};

}

std::vector<uint32_t> PluginDecoder::bytesClasses() const {
  std::vector<uint32_t> classes;
  for (const dec::AnnotationClass& k : info().annotationClasses) {
    if (std::holds_alternative<dec::BytesValue>(k.format)) classes.push_back(k.id);
  }
  return classes;
}

std::expected<void, std::string> PluginDecoder::checkSinkTakesBytes(const decode::AnnotationSink& sink) const {
  const std::vector<uint32_t> classes = bytesClasses();
  if (classes.empty() || sink.takesBytes()) return {};
  return std::unexpected(std::format("decoder '{}': its class {} shows bytes, but whoever takes its annotations "
                                     "cannot take bytes", info().name, classes.front()));
}

std::vector<std::string> PluginDecoder::wantedOutputs() {
  std::vector<std::string> wanted;
  for (const decode::OutputSpec& o : outputs()) {
    if (output(o.name) != nullptr) wanted.push_back(o.name);
  }
  return wanted;
}

ItemHandler PluginDecoder::itemsOnward() {
  return [this](std::string_view name, std::span<const dec::StreamItem> batch) {
    decode::StreamWriter* writer = output(name);
    if (writer == nullptr) return;
    for (const dec::StreamItem& i : batch) writer->put({i.begin, i.end, i.value, i.kind, i.flags});
  };
}

std::expected<FeedFunction, std::string> PluginDecoder::feedOf(const decode::CaptureSamples& samples,
                                                                const dec::JobSetup& setup) const {
  std::vector<uint32_t> bound;
  for (const dec::ChannelBinding& c : setup.channels) bound.push_back(c.channel);
  CaptureFeedOptions feed_options;
  feed_options.min_skip_samples = options_.min_skip_samples;
  feed_options.before_allocate = options_.job.before_allocate;
  feed_options.before_feed = options_.before_feed;
  if (const GrowingSamples* growing = growingOf(samples)) {
    return growingCaptureFeed(growing->capture(), growing->end(), std::move(bound), std::move(feed_options));
  }
  if (const auto* stored = dynamic_cast<const capture::RawBufferSignalView*>(&samples)) {
    return captureFeed(stored->buffer(), stored->extent(), stored->tail(), std::move(bound), std::move(feed_options));
  }
  if (const decode::SignalView* view = samples.signalView()) {
    return viewFeed(*view, std::move(bound), options_.job.before_allocate);
  }
  return std::unexpected(std::format("decoder '{}' cannot read samples of this capture", info().name));
}

std::expected<void, std::string> PluginDecoder::run(const decode::Reading& reading, decode::AnnotationSink& sink) {
  const dec::JobSetup setup = jobSetup(captureFacts(), wantedOutputs());
  const ItemInputs inputs = inputsOf(setup);
  const bool reads_items = reads() != decode::Reads::Samples;
  FeedFunction feed;
  if (!reads_items || !setup.channels.empty()) {
    auto made = feedOf(reading.samples, setup);
    if (!made) return std::unexpected(std::move(made.error()));
    feed = std::move(*made);
  }
  if (auto taken = checkSinkTakesBytes(sink); !taken) return taken;
  const decode::ReservedMemory waiting(memory_, options_.job.most_waiting_bytes);
  if (!waiting.isGranted()) {
    return std::unexpected(std::format("decoder '{}': no memory is left for its results", info().name));
  }
  auto program = borrowProgram();
  if (!program) return std::unexpected(std::move(program.error()));
  DecoderPluginClient& client = (*program)->client();
  if (options_.on_job_client) options_.on_job_client(client);
  const GrowingSamples* growing = growingOf(reading.samples);
  auto asked = askProgram(**program, captureFacts(), growing != nullptr ? growing->capture().get() : nullptr);
  if (!asked) {
    if (on_checked_ && asked.error().kind == JobFailure::Refused) on_checked_(asked.error().message);
    return std::unexpected(std::move(asked.error().message));
  }
  if (on_checked_) on_checked_(std::nullopt);

  AnnotationsOnward annotations(sink, bytesClasses());
  DecodeJobOptions& job = asked->job;
  job.on_byte_values = annotations.byteValuesHandler();
  auto result = !feed ? client.decodeItems(setup, inputs, job, annotations.handler(), itemsOnward(),
                                           annotations.settledHandler())
                : !reads_items
                    ? client.decode(setup, std::move(feed), job, annotations.handler(), itemsOnward(),
                                    annotations.settledHandler())
                    : client.decodeMixed(setup, std::move(feed), inputs, job, annotations.handler(), itemsOnward(),
                                         annotations.settledHandler());
  if (result) return {};
  if (result.error().kind == JobFailure::NoAnswer) (*program)->didNotAnswer();
  return std::unexpected(std::move(result.error().message));
}

ItemInputs PluginDecoder::inputsOf(const dec::JobSetup& setup) {
  ItemInputs inputs;
  for (const dec::InputBinding& b : setup.inputs) inputs[b.name] = input(b.name);
  return inputs;
}

std::expected<void, std::string> addPluginDecoders(decode::DecoderRegistry& registry,
                                                   std::shared_ptr<DecoderPluginClient> client,
                                                   PluginDecoderOptions options) {
  for (const dec::DecoderInfo& info : client->info().decoders) {
    auto added = registry.add(info.name, [client, info, options] {
      return std::make_unique<PluginDecoder>(client, info, options);
    });
    if (!added) return added;
  }
  return {};
}

std::expected<void, std::string> addPluginDecoders(decode::DecoderRegistry& registry,
                                                   std::shared_ptr<DecoderPluginPool> pool,
                                                   PluginDecoderOptions options) {
  for (const dec::DecoderInfo& info : pool->info().decoders) {
    auto added = registry.add(info.name, [pool, info, options] {
      return std::make_unique<PluginDecoder>(pool, info, options);
    });
    if (!added) return added;
  }
  return {};
}

}
