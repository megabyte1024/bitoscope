/*
 * SPDX-License-Identifier: MIT
 */

#include "decoder_runtime.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <format>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include <capnp/message.h>

#include "decode_input.h"
#include "decode_ring_reader.h"
#include "decoder.h"
#include "decoder_events.h"
#include "frame_output.h"
#include "ipc_decoder_build.h"
#include "numbers_as_text.h"
#include "prepared_job.h"

namespace bitoscope::plugin_c_sdk {

using display_text::withThousands;

namespace dec = ipc::decoder;

namespace {

constexpr size_t kMaxReasonBytes = 4096;

std::string readableReason(std::string reason) {
  if (reason.size() <= kMaxReasonBytes) return reason;
  constexpr auto continuesCharacter = [](char c) { return (static_cast<unsigned char>(c) & 0xC0u) == 0x80u; };
  size_t end = kMaxReasonBytes;
  while (end > 0 && continuesCharacter(reason[end])) --end;
  reason.resize(end);
  return std::format("{} ... (rest was cut)", reason);
}

}

struct DecoderRuntime::Job {
  std::unique_ptr<PreparedJob> setup;
  RemoteItems* items = nullptr;
  std::unique_ptr<bitoscope_decode_input> input;
  bool cancelled = false;
  bool wantsTold = false;
};

class DecoderRuntime::RemoteItems final : public ItemSource {
 public:
  RemoteItems(uint64_t job, const std::vector<JobInput>& inputs) : job_(job) {
    for (const JobInput& i : inputs) inputs_.push_back({i.name, i.bound, false, std::nullopt});
  }

  std::expected<void, std::string> request(uint32_t input) override {
    std::string name;
    {
      std::lock_guard lock(mutex_);
      if (!error_.empty()) return std::unexpected(error_);
      inputs_[input].asked = true;
      name = inputs_[input].name;
    }
    auto payload = dec::encodeEvent(dec::DecoderEvent{job_, dec::ItemsWanted{name}});
    if (!payload) return std::unexpected(std::format("request for items of input '{}' could not be encoded: {}", name,
                                                     payload.error()));
    if (auto sent = sendFacetEvent(std::string(dec::kFacetName), std::move(*payload)); !sent) {
      return std::unexpected(std::format("request for items of input '{}' could not be sent to host: {}", name,
                                         sent.error()));
    }
    return {};
  }

  std::expected<std::optional<ItemBatchIn>, std::string> await(uint32_t input, uint64_t wait_ms) override {
    std::unique_lock lock(mutex_);
    cv_.wait_for(lock, std::chrono::milliseconds(wait_ms),
                 [&] { return !error_.empty() || inputs_[input].arrived.has_value(); });
    if (!error_.empty()) return std::unexpected(error_);
    return std::exchange(inputs_[input].arrived, std::nullopt);
  }

  void awaitAny(std::span<const uint32_t> inputs, uint64_t wait_ms) override {
    std::unique_lock lock(mutex_);
    cv_.wait_for(lock, std::chrono::milliseconds(wait_ms), [&] {
      return !error_.empty() ||
             std::ranges::any_of(inputs, [this](uint32_t input) { return inputs_[input].arrived.has_value(); });
    });
  }

  void heartbeat() override {
    if (auto payload = dec::encodeEvent(dec::DecoderEvent{job_, dec::AnnotationBatch{}})) {
      (void)sendFacetEvent(std::string(dec::kFacetName), std::move(*payload));
    }
  }

  std::expected<void, std::string> deliver(const dec::ItemFeed& feed) {
    std::lock_guard lock(mutex_);
    const auto it = std::find_if(inputs_.begin(), inputs_.end(),
                                 [&](const Input& i) { return i.bound && i.name == feed.input; });
    std::string refused;
    if (it == inputs_.end()) {
      fail(std::format("host sent items of input '{}', which job does not read", feed.input));
      refused = std::format("job {} does not read input '{}'", job_, feed.input);
    } else if (!it->asked || it->arrived) {
      fail(std::format("host sent items of input '{}' that were not asked for", feed.input));
      refused = std::format("job {} did not ask for items of input '{}'", job_, feed.input);
    }
    if (!refused.empty()) {
      cv_.notify_all();
      return std::unexpected(std::move(refused));
    }
    ItemBatchIn batch;
    batch.items.reserve(feed.items.size());
    for (const dec::StreamItem& i : feed.items) batch.items.push_back({i.begin, i.end, i.value, i.kind, i.flags});
    batch.last = feed.last;
    batch.told = feed.told;
    it->arrived = std::move(batch);
    it->asked = false;
    cv_.notify_all();
    return {};
  }

  std::optional<std::string> failure() {
    std::lock_guard lock(mutex_);
    return error_.empty() ? std::nullopt : std::optional<std::string>(error_);
  }

 private:
  struct Input {
    std::string name;
    bool bound = false;
    bool asked = false;
    std::optional<ItemBatchIn> arrived;
  };
  void fail(std::string why) {
    if (error_.empty()) error_ = std::move(why);
  }

  uint64_t job_;
  std::mutex mutex_;
  std::condition_variable cv_;
  std::vector<Input> inputs_;
  std::string error_;
};

DecoderRuntime::DecoderRuntime(const DecoderFacetRegistration& facet) : facet_(facet) {}

DecoderRuntime::~DecoderRuntime() { abandon(); }

void DecoderRuntime::abandon() {
  std::deque<std::unique_ptr<Job>> dropped;
  {
    std::lock_guard lock(mutex_);
    stopping_ = true;
    if (running_ != nullptr) {
      running_->cancelled = true;
      running_->input->cancel();
    }
    dropped.swap(queue_);
  }
  cv_.notify_all();
  if (worker_.joinable()) worker_.join();
  if (keeper_.joinable()) keeper_.join();
  dropped.clear();
}

FacetAnswer DecoderRuntime::handle(std::span<const uint8_t> payload) {
  auto command = dec::decodeCommand(payload);
  if (!command) {
    return ipc::Refusal{std::format("decoder facet cannot act on this command: {}", command.error().message)};
  }
  if (const auto* c = std::get_if<dec::CheckJob>(&command->action)) return check(command->jobId, c->setup);
  if (const auto* s = std::get_if<dec::DecodeStart>(&command->action)) return start(command->jobId, *s);
  if (std::holds_alternative<dec::CancelJob>(command->action)) return cancel(command->jobId);
  return feed(command->jobId, std::get<dec::ItemFeed>(command->action));
}

ipc::FacetReply DecoderRuntime::feed(uint64_t id, const dec::ItemFeed& f) {
  std::lock_guard lock(mutex_);
  if (running_ == nullptr || running_->setup->id != id || running_->items == nullptr) {
    return ipc::FacetReply{false, std::format("job {} is not running: its items have nowhere to go", id), {}};
  }
  if (auto delivered = running_->items->deliver(f); !delivered) {
    return ipc::FacetReply{false, std::move(delivered.error()), {}};
  }
  return ipc::FacetReply{true, std::format("job {} took {} items of input '{}'", id, withThousands(f.items.size()),
                                           f.input),
                         {}};
}

std::expected<std::unique_ptr<DecoderRuntime::Job>, std::string> DecoderRuntime::prepare(uint64_t id,
                                                                                         const dec::JobSetup& setup) {
  auto prepared = prepareJob(facet_.decoders, id, setup);
  if (!prepared) return std::unexpected(readableReason(std::move(prepared.error())));
  auto job = std::make_unique<Job>();
  job->setup = std::move(*prepared);
  return job;
}

ipc::FacetReply DecoderRuntime::check(uint64_t id, const dec::JobSetup& setup) {
  auto job = prepare(id, setup);
  if (!job) return ipc::FacetReply{false, std::move(job.error()), {}};
  return ipc::FacetReply{true, std::format("decoder '{}' accepts job", setup.decoder),
                         dec::encodeCheckAnswer({(*job)->setup->lookAhead, (*job)->setup->late})};
}

ipc::FacetReply DecoderRuntime::start(uint64_t id, const dec::DecodeStart& s) {
  {
    std::lock_guard lock(mutex_);
    const bool known = (running_ != nullptr && running_->setup->id == id) ||
                       std::any_of(queue_.begin(), queue_.end(), [&](const auto& j) { return j->setup->id == id; });
    if (known) return ipc::FacetReply{false, std::format("job {} is running or queued already", id), {}};
  }
  auto job = prepare(id, s.setup);
  if (!job) return ipc::FacetReply{false, std::move(job.error()), {}};
  Job& j = **job;
  j.wantsTold = s.setup.wantsTold;
  PreparedJob& prepared = *j.setup;
  if (prepared.totalIsBound && !j.wantsTold && (prepared.channels.empty() || !s.setup.inputs.empty())) {
    return ipc::FacetReply{false,
                           std::format("job {} of decoder '{}' {}", id, s.setup.decoder,
                                       decode::kStreamsNeedFinalLength),
                           {}};
  }
  if (!s.setup.outputs.empty() && s.setup.facts.totalSamples == 0) {
    ipc::FacetReply refused;
    refused.message = std::format("job {} wants items from output '{}' but names no capture length: its items could "
                                  "not be checked against capture", id, s.setup.outputs.front());
    return refused;
  }

  const bool readsItems = !prepared.declaredInputs.empty();
  if (readsItems && prepared.channels.empty()) {
    const std::string what = std::format("job {} of upper decoder '{}'", id, s.setup.decoder);
    if (!s.ringName.empty()) {
      return ipc::FacetReply{false, std::format("{} names ring; upper decoder reads its inputs from host", what), {}};
    }
    if (s.setup.facts.totalSamples == 0) {
      return ipc::FacetReply{false, std::format("{} names no capture length: its annotations are in capture samples",
                                                what), {}};
    }
    std::vector<ItemInputSpec> specs;
    for (const JobInput& i : prepared.declaredInputs) specs.push_back({i.name, i.bound});
    auto remote = std::make_unique<RemoteItems>(id, prepared.declaredInputs);
    j.items = remote.get();
    j.input = bitoscope_decode_input::fromItems(s.setup.facts.totalSamples, std::move(specs), std::move(remote),
                                                prepared.totalIsBound);
    j.input->setProgressStep(s.setup.progressStep);
    return queue(std::move(*job));
  }

  auto reader = plugin_ring::DecodeRingReader::open(s.ringName, id, static_cast<uint32_t>(prepared.channels.size()));
  if (!reader) {
    return ipc::FacetReply{false, std::format("ring \"{}\" of job {} cannot be opened: {}", s.ringName, id,
                                              reader.error()),
                           {}};
  }
  if (reader->slotCount() != s.ring.slotCount || reader->ring().slotPayloadBytes() != s.ring.slotPayloadBytes) {
    return ipc::FacetReply{false,
                           std::format("ring \"{}\" of job {} has {} slots of {} bytes; DECODE says {} slots of {} "
                                       "bytes", s.ringName, id, withThousands(reader->slotCount()),
                                       withThousands(reader->ring().slotPayloadBytes()),
                                       withThousands(s.ring.slotCount), withThousands(s.ring.slotPayloadBytes)),
                           {}};
  }
  j.input = bitoscope_decode_input::fromRing(std::move(*reader));
  j.input->setProgressStep(s.setup.progressStep);
  if (prepared.totalIsBound) {
    j.input->setBound(prepared.totalSamples);
  } else {
    j.input->setLength(prepared.totalSamples);
  }
  if (readsItems) {
    std::vector<ItemInputSpec> specs;
    for (const JobInput& i : prepared.declaredInputs) specs.push_back({i.name, i.bound});
    auto remote = std::make_unique<RemoteItems>(id, prepared.declaredInputs);
    RemoteItems* items = remote.get();
    if (auto added = j.input->addItems(std::move(specs), std::move(remote)); !added) {
      return ipc::FacetReply{false, std::format("job {} cannot read its items: {}", id, added.error()), {}};
    }
    j.items = items;
  }
  return queue(std::move(*job));
}

ipc::FacetReply DecoderRuntime::queue(std::unique_ptr<Job> job) {
  const uint64_t id = job->setup->id;
  std::string where;
  {
    std::lock_guard lock(mutex_);
    if (!worker_.joinable()) {
      try {
        worker_ = std::thread([this] { work(); });
        keeper_ = std::thread([this] { keep(); });
      } catch (const std::system_error& e) {
        if (worker_.joinable()) {
          stopping_ = true;
        }
        return ipc::FacetReply{false, std::format("no job thread could be started: {}", e.what()), {}};
      }
    }
    if (stopping_) return ipc::FacetReply{false, "decoder plugin is stopping", {}};
    if (running_ != nullptr || !queue_.empty()) {
      where = std::format(" (queued behind job {})", queue_.empty() ? running_->setup->id : queue_.back()->setup->id);
    }
    queue_.push_back(std::move(job));
  }
  cv_.notify_all();
  return ipc::FacetReply{true, std::format("job {} accepted{}", id, where), {}};
}

ipc::FacetReply DecoderRuntime::cancel(uint64_t id) {
  std::unique_ptr<Job> queued;
  {
    std::lock_guard lock(mutex_);
    if (running_ != nullptr && running_->setup->id == id) {
      running_->cancelled = true;
      running_->input->cancel();
      return ipc::FacetReply{true, std::format("job {} is cancelled", id), {}};
    }
    const auto it = std::find_if(queue_.begin(), queue_.end(), [&](const auto& j) { return j->setup->id == id; });
    if (it == queue_.end()) {
      return ipc::FacetReply{true, std::format("no job {} is running or queued (it may have ended)", id), {}};
    }
    queued = std::move(*it);
    queue_.erase(it);
  }
  queued->input.reset();
  auto payload = dec::encodeEvent(
      dec::DecoderEvent{id, dec::DecodeEnded{dec::DecodeStatus::cancelled, "cancelled by host", 0, 0}});
  if (payload) {
    if (auto sent = sendFacetEvent(std::string(dec::kFacetName), std::move(*payload)); !sent) {
      logLine(ipc::LogLevel::error, std::format("job {}'s end could not be sent: {}", id, sent.error()));
    }
  }
  return ipc::FacetReply{true, std::format("job {} is cancelled (it had not started)", id), {}};
}

void DecoderRuntime::work() {
  for (;;) {
    std::unique_ptr<Job> job;
    {
      std::unique_lock lock(mutex_);
      cv_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
      if (stopping_) return;
      job = std::move(queue_.front());
      queue_.pop_front();
      running_ = job.get();
    }
    run(*job);
  }
}

void DecoderRuntime::keep() {
  std::unique_lock lock(mutex_);
  for (;;) {
    if (cv_.wait_for(lock, std::chrono::milliseconds(kQueuedHeartbeatMs), [this] { return stopping_; })) return;
    for (const auto& job : queue_) job->input->heartbeat();
  }
}

namespace {

size_t fittingWithBytes(const DeliveryCheck& check, std::span<const bitoscope_annotation> batch,
                        std::span<const std::vector<uint8_t>> values) {
  const size_t most = (std::min)(kAnnotationBatch, batch.size());
  size_t bytes = 0;
  for (size_t n = 0; n < most; ++n) {
    if (check.showsBytes(batch[n].cls)) bytes += messageBytesOf(values[batch[n].value].size());
    if (n != 0 && bytes > kByteBatch) return n;
  }
  return most;
}

}

void DecoderRuntime::run(Job& runtimeJob) {
  PreparedJob& job = *runtimeJob.setup;
  const DeliveryCheck check(*job.decoder);
  uint64_t sent = 0;
  std::span<const std::vector<uint8_t>> table;
  bitoscope_annotations out(runtimeJob.input.get(), [&](std::span<const bitoscope_annotation> batch, const Marks& marks)
                                                        -> std::expected<void, std::string> {
    const std::span<const std::vector<uint8_t>> values = std::exchange(table, {});
    if (auto why = check.refusal(batch, values.size())) return std::unexpected(std::move(*why));
    const bool anyBytes = check.anyBytes();
    size_t at = 0;
    do {
      const auto chunk = batch.subspan(at, anyBytes ? fittingWithBytes(check, batch.subspan(at), values)
                                                    : (std::min)(kAnnotationBatch, batch.size() - at));
      at += chunk.size();
      dec::ByteValues chunkValues;
      if (anyBytes) {
        for (const bitoscope_annotation& a : chunk) {
          if (check.showsBytes(a.cls)) chunkValues.values.push_back(values[a.value]);
        }
      }
      if (!chunkValues.values.empty()) {
        auto values_payload = dec::encodeEvent(dec::DecoderEvent{job.id, std::move(chunkValues), 0});
        if (!values_payload) return std::unexpected(std::format("byte values could not be encoded: {}",
                                                                values_payload.error()));
        if (auto s = sendFacetEvent(std::string(dec::kFacetName), std::move(*values_payload)); !s) {
          return std::unexpected(std::format("byte values could not be sent to host: {}", s.error()));
        }
      }
      const dec::Marks mark = at == batch.size() ? dec::Marks{marks.settled, marks.told} : dec::Marks{};
      uint64_t nextValue = 0;
      const auto valueOf = [&](const bitoscope_annotation& a) {
        return anyBytes && check.showsBytes(a.cls) ? nextValue++ : a.value;
      };
      if (auto s = sendBuiltEvent([&](capnp::MessageBuilder& message) {
            dec::buildAnnotationEvent(message, job.id, mark, chunk, valueOf);
          });
          !s) {
        return std::unexpected(std::format("annotations could not be sent to host: {}", s.error()));
      }
      sent += chunk.size();
    } while (at < batch.size());
    return {};
  });

  out.onBytes([&table](std::span<const std::vector<uint8_t>> values) -> std::expected<void, std::string> {
    table = values;
    return {};
  });

  uint64_t itemsSent = 0;
  const auto sendItems = [&](uint32_t output, std::span<const bitoscope_stream_item> batch)
      -> std::expected<void, std::string> {
    const std::string& name = job.declaredOutputs[output].name;
    for (size_t at = 0; at < batch.size(); at += kItemBatch) {
      const auto chunk = batch.subspan(at, (std::min)(kItemBatch, batch.size() - at));
      if (auto s = sendBuiltEvent([&](capnp::MessageBuilder& message) {
            dec::buildItemEvent(message, job.id, dec::Marks{}, name, chunk);
          });
          !s) {
        return std::unexpected(std::format("stream items could not be sent to host: {}", s.error()));
      }
      itemsSent += chunk.size();
    }
    return {};
  };

  bitoscope_decode_input& in = *runtimeJob.input;
  if (runtimeJob.wantsTold) out.startTelling(job.late);
  decodePrepared(job, in, out, sendItems);
  const std::string& prefix = check.prefix();

  dec::DecodeEnded end;
  end.annotationCount = sent;
  end.samplesRead = in.holdsSamples() ? in.arrived() : 0;
  end.itemCount = itemsSent;
  end.itemsRead = in.itemsRead();
  bool cancelled = false;
  bool stopping = false;
  std::optional<std::string> fedOutOfTurn;
  {
    std::lock_guard lock(mutex_);
    cancelled = runtimeJob.cancelled;
    stopping = stopping_;
    running_ = nullptr;
    if (runtimeJob.items != nullptr) fedOutOfTurn = runtimeJob.items->failure();
  }
  if (fedOutOfTurn && !in.failed()) in.fail(std::move(*fedOutOfTurn));
  const bool samples_were_lost = in.failed() && in.integrityFailed();
  if (cancelled && !samples_were_lost) {
    end.status = dec::DecodeStatus::cancelled;
    end.error = "cancelled by host";
  } else if (in.failed()) {
    end.status = dec::DecodeStatus::failure;
    const std::string reason = in.error().empty() ? "job failed" : in.error();
    end.error = readableReason(in.outOfMemory() || in.error().empty() ? prefix + reason : reason);
  } else {
    end.status = dec::DecodeStatus::completed;
  }
  out.stopTelling();
  runtimeJob.input.reset();
  if (stopping) return;
  auto payload = dec::encodeEvent(dec::DecoderEvent{job.id, std::move(end)});
  if (!payload) {
    logLine(ipc::LogLevel::error, std::format("job {}'s end could not be encoded: {}", job.id, payload.error()));
    return;
  }
  if (auto s = sendFacetEvent(std::string(dec::kFacetName), std::move(*payload)); !s) {
    logLine(ipc::LogLevel::error, std::format("job {}'s end could not be sent: {}", job.id, s.error()));
  }
}

}
