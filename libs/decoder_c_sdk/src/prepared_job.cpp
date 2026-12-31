/*
 * SPDX-License-Identifier: MIT
 */

#include "prepared_job.h"

#include <algorithm>
#include <exception>
#include <format>
#include <functional>
#include <new>
#include <utility>
#include <variant>

#include "declared_decoder.h"
#include "numbers_as_text.h"
#include "plugin_model.h"

namespace bitoscope::plugin_c_sdk {

using display_text::withThousands;

namespace dec = ipc::decoder;

namespace {

constexpr const char* kHostSource = "host";

std::string describe(const bitoscope_annotation& a) {
  return std::format("annotation [{}, {}) in row {}, class {}, value {}", withThousands(a.begin), withThousands(a.end),
                     a.row, a.cls, a.value);
}

int cStreamType(decode::StreamType type) {
  switch (type) {
    case decode::StreamType::Words: return BITOSCOPE_STREAM_WORDS;
    case decode::StreamType::SpiTransfers: return BITOSCOPE_STREAM_SPI_TRANSFERS;
    case decode::StreamType::Packets: return BITOSCOPE_STREAM_PACKETS;
  }
  return 0;
}

struct SaidInCheck {
  const bitoscope_reply* reply = nullptr;
  uint64_t lookAhead = 0;
  uint64_t late = 0;
};
thread_local SaidInCheck tSaid;

int say(const bitoscope_reply* reply, uint64_t SaidInCheck::* what, uint64_t samples) {
  if (reply == nullptr) return BITOSCOPE_ERROR;
  if (tSaid.reply != reply) tSaid = {reply, 0, 0};
  tSaid.*what = samples;
  return BITOSCOPE_OK;
}

std::expected<void, std::string> callCheck(const DecoderRegistration& decoder, PreparedJob& job) {
  if (decoder.check == nullptr) return {};
  bitoscope_reply reply;
  tSaid = {};
  int status = BITOSCOPE_ERROR;
  try {
    status = decoder.check(decoder.user, &job.c, &reply);
  } catch (const std::exception& e) {
    reply.message = std::format("decoder '{}': check function threw: {}", decoder.info.name, e.what());
  } catch (...) {
    reply.message = std::format("decoder '{}': check function threw", decoder.info.name);
  }
  if (status == BITOSCOPE_OK) {
    if (tSaid.reply != &reply) return {};
    job.lookAhead = tSaid.lookAhead;
    job.late = tSaid.late;
    return {};
  }
  if (reply.message.empty()) {
    reply.message = std::format("decoder '{}' refused job (its check function returned {})", decoder.info.name, status);
  }
  return std::unexpected(std::move(reply.message));
}

std::vector<uint32_t> idsOf(const std::vector<dec::AnnotationClass>& classes) {
  std::vector<uint32_t> ids;
  for (const dec::AnnotationClass& k : classes) ids.push_back(k.id);
  return ids;
}

std::vector<uint32_t> idsOf(const std::vector<dec::Row>& rows) {
  std::vector<uint32_t> ids;
  for (const dec::Row& r : rows) ids.push_back(r.id);
  return ids;
}

class JobDecoder final : public decode::DeclaredDecoder {
 public:
  using Check = std::function<std::expected<void, std::string>()>;

  JobDecoder(const dec::DecoderInfo& info, Check check) : DeclaredDecoder(info), check_(std::move(check)) {}

 protected:
  std::expected<void, std::string> checkCaptureFacts(const decode::CaptureFacts&) const override { return check_(); }

 private:
  Check check_;
};

}

PreparedJob::PreparedJob(uint64_t jobId, const DecoderRegistration& registration, const dec::JobSetup& setup,
                         const decode::OptionMap& resolved, std::vector<decode::GuardedOutput> jobOutputs,
                         std::vector<JobInput> jobInputs)
    : id(jobId),
      decoder(&registration),
      declaredOutputs(std::move(jobOutputs)),
      declaredInputs(std::move(jobInputs)),
      totalSamples(setup.facts.totalSamples),
      totalIsBound(setup.facts.totalIsBound) {
  for (const dec::ChannelBinding& b : setup.channels) channelNames.push_back(b.name);
  for (size_t i = 0; i < setup.channels.size(); ++i) {
    channels.push_back({channelNames[i].c_str(), static_cast<uint32_t>(i), setup.channels[i].channel});
  }
  for (const dec::OptionSpec& spec : registration.info.options) {
    const auto value = resolved.find(spec.name);
    optionTexts.emplace_back(spec.name, value != resolved.end() ? value->second : spec.defaultValue);
  }
  for (const auto& [name, value] : optionTexts) options.push_back({name.c_str(), value.c_str()});
  for (const decode::GuardedOutput& o : declaredOutputs) {
    outputs.push_back({o.name.c_str(), cStreamType(o.type), o.width, o.wanted ? 1 : 0});
  }
  c.job_id = jobId;
  c.decoder = registration.info.name.c_str();
  c.channels = channels.empty() ? nullptr : channels.data();
  c.num_channels = channels.size();
  c.options = options.empty() ? nullptr : options.data();
  c.num_options = options.size();
  c.sample_rate_milli_hz = setup.facts.sampleRateMilliHz;
  c.capture_channels = setup.facts.channelCount;
  c.total_samples = setup.facts.totalSamples;
  c.total_is_bound = setup.facts.totalIsBound ? 1 : 0;
  c.progress_step = setup.progressStep;
  c.outputs = outputs.empty() ? nullptr : outputs.data();
  c.num_outputs = outputs.size();
  for (const JobInput& i : declaredInputs) inputs.push_back({i.name.c_str(), cStreamType(i.type), i.width, i.bound ? 1 : 0});
  c.inputs = inputs.empty() ? nullptr : inputs.data();
  c.num_inputs = inputs.size();
}

std::expected<std::unique_ptr<PreparedJob>, std::string> prepareJob(std::span<const DecoderRegistration> decoders,
                                                                    uint64_t id, const dec::JobSetup& setup) {
  const DecoderRegistration* found = nullptr;
  std::string names;
  for (const DecoderRegistration& d : decoders) {
    if (d.info.name == setup.decoder) found = &d;
    names += std::format("{}{}", names.empty() ? "" : ", ", d.info.name);
  }
  if (found == nullptr) {
    return std::unexpected(std::format("this plugin has no decoder '{}' (it has: {})", setup.decoder,
                                       names.empty() ? std::string("none") : names));
  }
  decode::ChannelMap channels;
  for (const dec::ChannelBinding& b : setup.channels) {
    if (!channels.emplace(b.name, b.channel).second) return std::unexpected(std::format("'{}' is given twice", b.name));
  }
  decode::OptionMap options;
  for (const dec::OptionValue& o : setup.options) {
    if (!options.emplace(o.name, o.value).second) return std::unexpected(std::format("'{}' is given twice", o.name));
  }
  decode::InputMap inputs;
  for (const dec::InputBinding& b : setup.inputs) {
    const std::optional<decode::StreamType> type = decode::streamTypeOf(b.type);
    if (!type) {
      return std::unexpected(std::format("input '{}' carries stream type this plugin does not know ({})", b.name,
                                         static_cast<unsigned>(b.type)));
    }
    const decode::BoundInput bound{kHostSource, decode::OutputSpec{b.name, "", *type, b.width, "", ""}, b.width, ""};
    if (!inputs.emplace(b.name, bound).second) return std::unexpected(std::format("'{}' is given twice", b.name));
  }
  std::unique_ptr<PreparedJob> job;
  JobDecoder declared(found->info, [&]() { return callCheck(*found, *job); });
  if (auto configured = declared.configure(channels, options, inputs); !configured) {
    return std::unexpected(std::move(configured.error()));
  }
  const std::vector<decode::OutputSpec> declaredOutputs = declared.outputs();
  std::vector<decode::GuardedOutput> jobOutputs;
  for (const decode::OutputSpec& o : declaredOutputs) {
    const bool wanted = std::find(setup.outputs.begin(), setup.outputs.end(), o.name) != setup.outputs.end();
    jobOutputs.push_back({o.name, o.type, declared.resolvedWidth(o), wanted});
  }
  for (const std::string& wanted : setup.outputs) {
    const auto spec = std::find_if(declaredOutputs.begin(), declaredOutputs.end(),
                                   [&](const decode::OutputSpec& o) { return o.name == wanted; });
    if (spec == declaredOutputs.end()) {
      return std::unexpected(std::format("decoder '{}' has no output '{}'", setup.decoder, wanted));
    }
    if (!declared.outputAvailable(*spec)) {
      return std::unexpected(std::format("{}'s output '{}' needs its channel '{}' bound", decode::displayOf(declared),
                                         wanted, spec->requires_channel));
    }
  }
  std::vector<JobInput> jobInputs;
  for (const decode::InputSpec& i : declared.inputs()) {
    const auto b = std::find_if(setup.inputs.begin(), setup.inputs.end(),
                                [&](const dec::InputBinding& x) { return x.name == i.name; });
    jobInputs.push_back({i.name, i.type, b != setup.inputs.end() ? b->width : 0u, b != setup.inputs.end()});
  }
  job = std::make_unique<PreparedJob>(id, *found, setup, declared.resolvedOptions(), std::move(jobOutputs),
                                      std::move(jobInputs));
  const decode::CaptureFacts facts{setup.facts.sampleRateMilliHz, setup.facts.channelCount, setup.facts.totalSamples,
                                   setup.facts.totalIsBound};
  if (auto checked = declared.checkCapture(facts); !checked) return std::unexpected(std::move(checked.error()));
  return job;
}

DeliveryCheck::DeliveryCheck(const DecoderRegistration& decoder)
    : decoder_(decoder),
      prefix_(std::format("decoder '{}': ", decoder.info.name)),
      classIds_(idsOf(decoder.info.annotationClasses)),
      rowIds_(idsOf(decoder.info.rows)) {
  for (const dec::AnnotationClass& k : decoder.info.annotationClasses) {
    if (std::holds_alternative<dec::BytesValue>(k.format)) bytesClasses_.push_back(k.id);
  }
}

bool DeliveryCheck::showsBytes(uint32_t cls) const {
  return std::find(bytesClasses_.begin(), bytesClasses_.end(), cls) != bytesClasses_.end();
}

std::optional<std::string> DeliveryCheck::refusal(std::span<const bitoscope_annotation> batch, size_t byteValues) const {
  for (const bitoscope_annotation& a : batch) {
    if (!classIds_.contains(a.cls)) {
      return std::format("{}{} is of class {}, which decoder does not declare", prefix_, describe(a), a.cls);
    }
    if (!rowIds_.contains(a.row)) {
      return std::format("{}{} is in row {}, which decoder does not declare", prefix_, describe(a), a.row);
    }
  }
  if (bytesClasses_.empty() && byteValues == 0) return std::nullopt;
  std::vector<dec::Annotation> wire;
  wire.reserve(batch.size());
  for (const bitoscope_annotation& a : batch) wire.push_back({a.begin, a.end, a.row, a.cls, a.value});
  if (auto why = dec::checkByteReferences(decoder_.info, wire, byteValues)) return prefix_ + *why;
  return std::nullopt;
}

std::optional<std::string> DeliveryCheck::unnamedRow(std::span<const bitoscope_annotation> annotations) const {
  for (const bitoscope_annotation& a : annotations) {
    const auto cls = std::ranges::find(decoder_.info.annotationClasses, a.cls, &dec::AnnotationClass::id);
    if (cls == decoder_.info.annotationClasses.end() || cls->rows.empty()) continue;
    if (std::ranges::find(cls->rows, a.row) == cls->rows.end()) {
      return std::format("{}{}: class does not name this row", prefix_, describe(a));
    }
  }
  return std::nullopt;
}

std::optional<std::string> DeliveryCheck::unboundRow(std::span<const bitoscope_annotation> annotations,
                                                     std::span<const bitoscope_job_channel> bound) const {
  for (const bitoscope_annotation& a : annotations) {
    const auto row = std::ranges::find(decoder_.info.rows, a.row, &dec::Row::id);
    if (row == decoder_.info.rows.end() || row->requiresChannel.empty()) continue;
    const auto isNeeded = [&](const bitoscope_job_channel& c) { return row->requiresChannel == c.name; };
    if (std::ranges::none_of(bound, isNeeded)) {
      return std::format("{}{}: row needs channel '{}', which is not bound", prefix_, describe(a),
                         row->requiresChannel);
    }
  }
  return std::nullopt;
}

void decodePrepared(PreparedJob& job, bitoscope_decode_input& in, bitoscope_annotations& out,
                    bitoscope_annotations::DeliverItems deliverItems) {
  const DecoderRegistration& decoder = *job.decoder;
  const std::string prefix = std::format("decoder '{}': ", decoder.info.name);
  try {
    if (auto opened = out.openOutputs(job.outputs, job.totalSamples, std::move(deliverItems)); !opened) {
      in.fail(prefix + opened.error());
    }
  } catch (...) {
    in.failThrown();
  }
  int status = BITOSCOPE_ERROR;
  try {
    status = decoder.decode(decoder.user, &job.c, &in, &out);
  } catch (const std::bad_alloc&) {
    in.failOutOfMemory({});
  } catch (const std::exception& e) {
    in.fail(std::format("{}decode function threw: {}", prefix, e.what()));
  } catch (...) {
    in.fail(std::format("{}decode function threw", prefix));
  }
  try {
    if (status != BITOSCOPE_OK && !in.failed()) {
      in.fail(std::format("{}decode function returned {} without saying why", prefix, status));
    }
    if (!in.failed()) (void)out.finish();
    if (!in.failed() && in.drain()) {
      if (!job.totalIsBound && job.totalSamples != 0 && in.arrived() != job.totalSamples) {
        in.failIntegrity(std::format("host's stream ended after {} samples; job's capture has {}",
                                     withThousands(in.arrived()), withThousands(job.totalSamples)));
      } else {
        (void)out.itemsEndWithin(in.arrived());
      }
    }
    if (!in.failed()) (void)out.markEnd(in.arrived());
  } catch (...) {
    in.failThrown();
  }
}

}

extern "C" {

int bitoscope_reply_look_ahead_samples(bitoscope_reply* reply, uint64_t samples) {
  using bitoscope::plugin_c_sdk::SaidInCheck;
  return bitoscope::plugin_c_sdk::say(reply, &SaidInCheck::lookAhead, samples);
}

int bitoscope_reply_late_samples(bitoscope_reply* reply, uint64_t samples) {
  using bitoscope::plugin_c_sdk::SaidInCheck;
  return bitoscope::plugin_c_sdk::say(reply, &SaidInCheck::late, samples);
}

}
