/*
 * SPDX-License-Identifier: MIT
 */

#include "decoder_plugin_client.h"

#include "numbers_as_text.h"
#include "wait_guard.h"

#include <algorithm>
#include <format>
#include <new>
#include <span>
#include <utility>
#include <variant>

#include "decode_job.h"
#include "decode_job_run.h"
#include "ipc_protocol_version.h"
#include "job_verdict.h"
#include "memory_exhausted.h"
#include "plugin_process.h"

namespace bitoscope::decoder_host {

using display_text::withThousands;

namespace dec = ipc::decoder;

namespace {

std::string_view levelTag(ipc::LogLevel level) {
  switch (level) {
    case ipc::LogLevel::debug:
      return "[debug] ";
    case ipc::LogLevel::info:
      return "[info] ";
    case ipc::LogLevel::warning:
      return "[warning] ";
    case ipc::LogLevel::error:
      return "[error] ";
    case ipc::LogLevel::unspecified:
      break;
  }
  return "";
}

}

DecoderPluginClient::DecoderPluginClient(ClientOptions options) : options_(std::move(options)) {}

DecoderPluginClient::~DecoderPluginClient() { joinReaderThread(); }

void DecoderPluginClient::joinReaderThread() { connection_.reset(); }

std::expected<std::shared_ptr<DecoderPluginClient>, std::string> DecoderPluginClient::connect(
    std::unique_ptr<host::PluginLink> link, ClientOptions options, std::stop_token end_program) {
  if (!link) return std::unexpected(std::string("no link to decoder plugin was given"));
  std::shared_ptr<DecoderPluginClient> client(new DecoderPluginClient(std::move(options)));
  DecoderPluginClient* self = client.get();
  host::PluginEvents events;
  events.onLog = [self, program = link->name()](const ipc::LogEvent& e) {
    self->log(std::format("{}: {}{}", program, levelTag(e.level), e.message));
  };
  events.onFacetEvent = [self](const ipc::FacetEvent& e) { self->onFacetEvent(e); };
  events.onClosed = [self, program = link->name()](std::string_view words) { self->onClosed(program, words); };
  events.onNotice = [self](std::string_view notice) { self->log(notice); };
  events.onEndedByHost = client->options_.on_ended_by_host;
  client->connection_ =
      std::make_unique<host::PluginConnection>(std::move(link), std::move(events), client->options_.placement);
  const std::string& name = client->connection_->name();

  host::HandshakeOffer offer;
  offer.facets = {ipc::FacetRequest{std::string(dec::kFacetName), 1, 1}};
  const std::stop_callback ends(std::move(end_program), [self] { self->endProgram(); });
  auto reply = client->connection_->handshake(offer, client->options_.request_timeout);
  if (!reply) return std::unexpected(std::format("{}: handshake failed: {}", name, reply.error().message));
  const ipc::FacetInfo* facet = nullptr;
  for (const ipc::FacetInfo& f : reply->device.facets) {
    if (f.name == dec::kFacetName) facet = &f;
  }
  if (facet == nullptr) {
    return std::unexpected(std::format("{} is not decoder plugin: it offers no \"{}\" facet", name, dec::kFacetName));
  }
  if (!facet->unusable.empty()) {
    return std::unexpected(std::format("{}: its \"{}\" facet cannot be used: {}", name, dec::kFacetName,
                                       facet->unusable));
  }
  auto info = dec::decodeInfo(facet->info);
  if (!info) {
    return std::unexpected(std::format("{}: its \"{}\" facet's info does not decode: {}", name, dec::kFacetName,
                                       info.error().message));
  }
  client->info_ = std::move(*info);
  return client;
}

std::expected<std::shared_ptr<DecoderPluginClient>, std::string> DecoderPluginClient::start(
    const std::filesystem::path& executable, ClientOptions options, std::stop_token end_program) {
  host::PluginProcessOptions process;
  process.executable = executable;
  process.arguments = {"--device", std::string(kDecoderDeviceId)};
  process.arguments.insert(process.arguments.end(), options.arguments.begin(), options.arguments.end());
  process.placement = options.placement;
  process.memoryLimitBytes = options.memory_limit_mib * 1024 * 1024;
  if (options.on_log) process.onStderrLine = options.on_log;
  auto started = host::PluginProcess::start(std::move(process));
  if (!started) return std::unexpected(started.error());
  const uint64_t process_id = (*started)->processId();
  auto client = connect(std::move(*started), std::move(options), std::move(end_program));
  if (client) (*client)->process_id_ = process_id;
  return client;
}

const std::string& DecoderPluginClient::name() const { return connection_->name(); }

const dec::DecoderInfo* DecoderPluginClient::decoder(std::string_view name) const {
  for (const dec::DecoderInfo& d : info_.decoders) {
    if (d.name == name) return &d;
  }
  return nullptr;
}

std::optional<std::string> DecoderPluginClient::closedReason() const {
  std::lock_guard lock(mutex_);
  return closed_;
}

void DecoderPluginClient::log(std::string_view line) const {
  if (options_.on_log) options_.on_log(line);
}

uint64_t DecoderPluginClient::nextJobId() {
  std::lock_guard lock(mutex_);
  return next_job_id_++;
}

void DecoderPluginClient::endProgram() { connection_->close(std::chrono::milliseconds(0)); }

std::expected<ipc::Bytes, host::RequestError> DecoderPluginClient::ask(std::span<const uint8_t> payload,
                                                                       std::chrono::milliseconds timeout) {
  struct Awaited {
    explicit Awaited(DecoderPluginClient& to) : client(to) { count(1); }
    ~Awaited() { count(-1); }
    void count(int more) {
      {
        const std::lock_guard lock(client.mutex_);
        client.answers_awaited_ += more;
      }
      client.cv_.notify_all();
    }
    DecoderPluginClient& client;
  } awaited(*this);
  return connection_->command(dec::kFacetName, payload, timeout);
}

std::expected<void, host::RequestError> DecoderPluginClient::send(const dec::DecoderCommand& command,
                                                                  std::chrono::milliseconds timeout) {
  auto payload = dec::encodeCommand(command);
  if (!payload) {
    return std::unexpected(
        host::RequestError{host::RequestFailure::SendFailed, std::format("decoder command could not be encoded: {}",
                                                                         payload.error())});
  }
  if (auto answer = ask(*payload, timeout); !answer) return std::unexpected(std::move(answer.error()));
  return {};
}

std::expected<dec::CheckAnswer, JobError> DecoderPluginClient::checkJob(const dec::JobSetup& setup) {
  const auto fail = [&setup](JobFailure kind, std::string_view message) {
    return std::unexpected(JobError{kind, prefixed(setup.decoder, message), 0});
  };
  auto payload = dec::encodeCommand(dec::DecoderCommand{nextJobId(), dec::CheckJob{setup}});
  if (!payload) return fail(JobFailure::Failed, std::format("CHECK could not be encoded: {}", payload.error()));
  auto answer = ask(*payload, options_.request_timeout);
  if (!answer) {
    host::RequestError& e = answer.error();
    if (e.kind == host::RequestFailure::Rejected) {
      return std::unexpected(JobError{JobFailure::Refused, std::move(e.message), 0});
    }
    return fail(failureOf(e), std::format("decoder plugin did not answer CHECK: {}", e.message));
  }
  auto decoded = dec::decodeCheckAnswer(*answer);
  if (!decoded) {
    log(std::format("{}: answer to CHECK does not read, so default decode ring is used: {}", name(), decoded.error()));
    return dec::CheckAnswer{};
  }
  return *decoded;
}

namespace {

std::string sizeText(uint64_t bytes) {
  constexpr uint64_t kKiB = 1024;
  constexpr uint64_t kMiB = kKiB * 1024;
  if (bytes % kMiB == 0) return std::format("{} MiB", withThousands(bytes / kMiB));
  if (bytes % kKiB == 0) return std::format("{} KiB", withThousands(bytes / kKiB));
  return std::format("{} bytes", withThousands(bytes));
}

}

std::string WindowWarning::text() const {
  return std::format("it may need window of {} samples at once for this job; decode ring holds at least {} samples "
                     "({} for each bound channel) even if nothing packs - job fails if signal does not pack well "
                     "enough; lower sample rate avoids this", withThousands(window_samples),
                     withThousands(floor_samples), sizeText(ring_bytes_per_channel));
}

SizedJob sizedFor(const DecodeJobOptions& base, uint64_t look_ahead_samples) {
  SizedJob sized{base, std::nullopt};
  if (look_ahead_samples == 0 || base.slot_bytes_per_channel == 0) return sized;
  sized.job.fill_slots = true;
  const uint64_t slot_samples = base.slot_bytes_per_channel * 8;
  const uint64_t covering = look_ahead_samples / slot_samples + (look_ahead_samples % slot_samples != 0 ? 1 : 0);
  const uint64_t slots = covering + kRingSlackSlots;
  if (slots <= base.slot_count) return sized;
  const uint64_t largest =
      (std::min)(base.max_ring_bytes_per_channel / base.slot_bytes_per_channel, uint64_t{UINT32_MAX});
  if (slots <= largest) {
    sized.job.slot_count = static_cast<uint32_t>(slots);
    return sized;
  }
  sized.job.slot_count = static_cast<uint32_t>((std::max)(largest, uint64_t{base.slot_count}));
  const uint64_t counted = sized.job.slot_count > kRingSlackSlots ? sized.job.slot_count - kRingSlackSlots : 0;
  sized.warning = WindowWarning{look_ahead_samples, counted * slot_samples,
                                uint64_t{sized.job.slot_count} * base.slot_bytes_per_channel};
  return sized;
}

void DecoderPluginClient::onFacetEvent(const ipc::FacetEvent& event) {
  if (event.facet != dec::kFacetName) {
    log(std::format("{}: event of facet \"{}\", which decoder plugin does not have, was ignored", name(), event.facet));
    return;
  }
  auto decoded = dec::decodeEvent(event.payload);
  if (!decoded) {
    log(std::format("{}: decoder event that does not decode was ignored: {}", name(), decoded.error().message));
    const std::string why = std::format(
        "event of decoder plugin did not decode, so annotations may have been lost: {}", decoded.error().message);
    {
      std::lock_guard lock(mutex_);
      for (auto& [id, job] : jobs_) {
        if (!job->notes.end) job->noteUndecodable(why);
      }
      ++news_;
    }
    cv_.notify_all();
    return;
  }
  {
    std::unique_lock lock(mutex_);
    waitForRoom(lock, decoded->jobId, DecodeJob::bytesToQueue(*decoded));
    const auto it = jobs_.find(decoded->jobId);
    if (it == jobs_.end()) {
      return;
    }
    DecodeJob& job = *it->second;
    if (job.notes.end) return;
    job.heard = true;
    if (job.byte_values && !std::holds_alternative<dec::ByteValues>(decoded->body) &&
        !std::holds_alternative<dec::AnnotationBatch>(decoded->body)) {
      job.noteUndecodable("byte values arrived, but no annotations came to use them");
    }
    if (auto* values = std::get_if<dec::ByteValues>(&decoded->body)) {
      if (job.byte_values) job.noteUndecodable("byte values arrived twice, with no annotations between");
      job.byte_values = std::move(values->values);
    } else if (auto* batch = std::get_if<dec::AnnotationBatch>(&decoded->body)) {
      const size_t arriving = batch->annotations.size();
      job.notes.annotations_received += arriving;
      std::vector<std::vector<uint8_t>> table;
      if (job.byte_values) table = std::move(*job.byte_values);
      job.byte_values.reset();
      if (job.shows_bytes || !table.empty()) {
        const dec::DecoderInfo none;
        const dec::DecoderInfo& info = job.info != nullptr ? *job.info : none;
        if (auto refused = dec::checkByteReferences(info, batch->annotations, table.size())) {
          job.noteUndecodable(std::move(*refused));
          batch->annotations.clear();
          decoded->settled = 0;
        }
      }
      job.leaveOutLate(batch->annotations, table);
      if (job.notes.told_late) {
        batch->annotations.clear();
        table.clear();
        decoded->settled = decoded->told = 0;
      }
      const uint64_t told = decoded->told > job.told ? decoded->told : 0;
      job.told = (std::max)(job.told, told);
      if (arriving != 0 || decoded->settled != 0 || told != 0) {
        job.queue({{}, {}, std::move(batch->annotations), std::move(table), decoded->settled, told}, "annotations");
      }
    } else if (auto* items = std::get_if<dec::ItemBatch>(&decoded->body)) {
      if (!std::ranges::contains(job.outputs, items->output)) {
        job.noteUndecodable(
            std::format("decoder plugin sent items of output '{}', which job did not ask for", items->output));
      } else {
        job.notes.items_received += items->items.size();
        job.leaveOutLate(items->output, items->items);
        if (job.notes.told_late) items->items.clear();
        if (!items->items.empty()) {
          job.queue({std::move(items->output), std::move(items->items), {}, {}, 0, 0}, "items");
        }
      }
    } else if (auto* wanted = std::get_if<dec::ItemsWanted>(&decoded->body)) {
      if (!job.inputs.contains(wanted->input)) {
        job.noteUndecodable(
            std::format("decoder plugin asked for items of input '{}', which job does not read", wanted->input));
      } else {
        try {
          job.wanted.push_back(std::move(wanted->input));
        } catch (const std::bad_alloc&) {
          if (!job.notes.out_of_memory) job.notes.out_of_memory = "out of memory queuing plugin's request for items";
        }
      }
    } else {
      job.notes.end = std::get<dec::DecodeEnded>(std::move(decoded->body));
      if (job.options.on_job_event) job.options.on_job_event(JobEvent::Ended);
    }
    ++news_;
  }
  cv_.notify_all();
}

void DecoderPluginClient::waitForRoom(std::unique_lock<std::mutex>& lock, uint64_t job_id, uint64_t arriving) {
  const auto roomOrNoWait = [&] {
    const auto job = jobs_.find(job_id);
    return answers_awaited_ != 0 || job == jobs_.end() || job->second->hasRoomFor(arriving);
  };
  if (arriving == 0 || roomOrNoWait()) return;
  if (const DecodeJobOptions& options = jobs_.at(job_id)->options; options.on_job_event) {
    options.on_job_event(JobEvent::HeldBack);
  }
  reader_waits_ = true;
  cv_.wait(lock, roomOrNoWait);
  reader_waits_ = false;
  ++reader_waits_over_;
}

void DecoderPluginClient::onClosed(std::string_view program, std::string_view words) {
  {
    std::lock_guard lock(mutex_);
    if (!closed_) closed_ = host::textOrOutOfMemory([&] { return std::format("{}: {}", program, words); });
    ++news_;
  }
  cv_.notify_all();
}

std::expected<JobResult, JobError> DecoderPluginClient::decode(const dec::JobSetup& setup, FeedFunction feed,
                                                               const DecodeJobOptions& options,
                                                               AnnotationHandler on_annotations, ItemHandler on_items,
                                                               SettledHandler on_settled) {
  wait_guard::mayWait("DecoderPluginClient::decode");
  const auto refuse = [&setup](std::string_view message) {
    return std::unexpected(JobError{JobFailure::Refused, prefixed(setup.decoder, message), 0});
  };
  if (setup.channels.empty()) return refuse("decode job needs at least one bound channel");
  if (options.slot_count == 0 || options.slot_bytes_per_channel < 8 || options.slot_bytes_per_channel % 8 != 0) {
    return refuse("decode ring needs at least one slot, of whole number of 64-bit words channel");
  }
  if (!feed) return refuse("decode job needs feed");
  return DecodeJobRun(*this, {setup, options, std::move(feed), nullptr, std::move(on_annotations), std::move(on_items),
                              std::move(on_settled)})
      .run();
}

std::expected<JobResult, JobError> DecoderPluginClient::decodeItems(const dec::JobSetup& setup, const ItemInputs& inputs,
                                                                    const DecodeJobOptions& options,
                                                                    AnnotationHandler on_annotations, ItemHandler on_items,
                                                                    SettledHandler on_settled) {
  const auto refuse = [&setup](std::string_view message) {
    return std::unexpected(JobError{JobFailure::Refused, prefixed(setup.decoder, message), 0});
  };
  if (!setup.channels.empty()) return refuse("upper decoder's job binds inputs, not channels");
  if (setup.inputs.empty()) return refuse("upper decoder's job binds at least one input");
  for (const dec::InputBinding& b : setup.inputs) {
    const auto it = inputs.find(b.name);
    if (it == inputs.end() || !isGiven(it->second)) {
      return refuse(std::format("input '{}' is bound, but job was given no stream for it", b.name));
    }
  }
  return DecodeJobRun(*this, {setup, options, {}, &inputs, std::move(on_annotations), std::move(on_items),
                              std::move(on_settled)})
      .run();
}

std::expected<JobResult, JobError> DecoderPluginClient::decodeMixed(const dec::JobSetup& setup, FeedFunction feed,
                                                                    const ItemInputs& inputs, const DecodeJobOptions& options,
                                                                    AnnotationHandler on_annotations, ItemHandler on_items,
                                                                    SettledHandler on_settled) {
  const auto refuse = [&setup](std::string_view message) {
    return std::unexpected(JobError{JobFailure::Refused, prefixed(setup.decoder, message), 0});
  };
  if (setup.channels.empty()) return refuse("job that reads samples and streams binds at least one channel");
  if (setup.inputs.empty()) return refuse("job that reads samples and streams binds at least one input");
  if (options.slot_count == 0 || options.slot_bytes_per_channel < 8 || options.slot_bytes_per_channel % 8 != 0) {
    return refuse("decode ring needs at least one slot, of whole number of 64-bit words channel");
  }
  for (const dec::InputBinding& b : setup.inputs) {
    const auto it = inputs.find(b.name);
    if (it == inputs.end() || !isGiven(it->second)) {
      return refuse(std::format("input '{}' is bound, but job was given no stream for it", b.name));
    }
  }
  if (!feed) return refuse("decode job needs feed");
  return DecodeJobRun(*this, {setup, options, std::move(feed), &inputs, std::move(on_annotations), std::move(on_items),
                              std::move(on_settled)})
      .run();
}

}
