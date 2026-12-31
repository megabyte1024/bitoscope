/*
 * SPDX-License-Identifier: MIT
 */

#include "cli_acquire.h"

#include <bit>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cli_output_check.h"
#include "cli_settings.h"
#include "cli_units.h"
#include "outcome_texts.h"
#include "reached_text.h"
#include "row_from_matches.h"

namespace bitoscope::cli {

namespace acquire_detail {

std::string describeTriggeredPlan(uint32_t channels, uint64_t sample_rate_milli_hz, uint64_t pre, uint64_t post) {
  namespace pd = bitoscope::capture::plan_detail;
  const uint64_t total = pre + post;
  const uint64_t bytes_per_channel = total / 8 + (total % 8 != 0 ? 1 : 0);
  const uint64_t total_bytes = bytes_per_channel * channels;
  return std::format(
      "{} {}, {}, {} samples ({}): {} before trigger ({}), {} after it ({}), {} "
      "uncompressed",
      channels, channels == 1 ? "channel" : "channels", bitoscope::display_text::formatFrequency(sample_rate_milli_hz),
      pd::withThousands(total), pd::formatDuration(total, sample_rate_milli_hz), pd::withThousands(pre),
      pd::formatDuration(pre, sample_rate_milli_hz), pd::withThousands(post),
      pd::formatDuration(post, sample_rate_milli_hz), pd::formatSize(total_bytes));
}

void report(std::ostream& out, const bitoscope::capture::CaptureSummary& summary,
            const bitoscope::capture::CapturePlan& plan, const bitoscope::capture::CaptureSession& session) {
  namespace pd = bitoscope::capture::plan_detail;
  out << "captured " << pd::withThousands(summary.stored_samples) << " of "
      << pd::withThousands(summary.requested_samples) << " samples ("
      << pd::formatDuration(summary.stored_samples, plan.sampleRateMilliHz()) << " of "
      << pd::formatDuration(summary.requested_samples, plan.sampleRateMilliHz()) << ")\n"
      << "capture id " << acquisition::formatCaptureId(summary.capture_id) << "\n";
  if (const auto origin = session.triggerOrigin(); origin.has_value()) {
    const auto index = session.triggerSampleIndex();
    out << "trigger fired at sample " << pd::withThousands(*index) << " (sample "
        << pd::withThousands(*index - *origin) << " of saved capture)\n";
  }
  if (summary.foreign_chunks != 0) {
    out << "note: " << pd::withThousands(summary.foreign_chunks)
        << " chunk(s) of another capture were ignored (late chunk of earlier attempt or run)\n";
  }
  out << std::flush;
}

void reportShort(std::ostream& out, const bitoscope::capture::CaptureSummary& summary,
                 const bitoscope::capture::CapturePlan& plan, const bitoscope::capture::CaptureSession& session) {
  namespace pd = bitoscope::capture::plan_detail;
  out << acquisition::describeEnd(bitoscope::capture::CaptureStatus::Full, 0, std::nullopt)
      << ": captured " << pd::withThousands(summary.stored_samples)
      << " of " << pd::withThousands(summary.requested_samples) << " samples ("
      << pd::formatDuration(summary.stored_samples, plan.sampleRateMilliHz()) << " of "
      << pd::formatDuration(summary.requested_samples, plan.sampleRateMilliHz())
      << "); what was captured is whole and is kept (--on-memory-full discard throws it away "
         "instead)\n";
  report(out, summary, plan, session);
}

}

namespace {

class CliAcquisitionEvents final : public acquisition::AcquisitionEvents {
 public:
  CliAcquisitionEvents(std::ostream& out, std::ostream* err, TerminalLine* terminal, std::optional<uint32_t> status_columns,
                       uint64_t status_interval_ms, const bitoscope::host::pipe::DriverDevice& session)
      : out_(out),
        err_(err),
        terminal_(terminal),
        status_columns_(status_columns),
        status_interval_ms_(status_interval_ms),
        session_(session) {}

  void planned([[maybe_unused]] uint32_t device, const bitoscope::capture::CapturePlan& plan,
               const std::optional<bitoscope::trigger::TriggerRequest>& trigger) override {
    out_ << (trigger.has_value() ? acquire_detail::describeTriggeredPlan(plan.channels(), plan.sampleRateMilliHz(),
                                                                         trigger->pre_trigger_samples,
                                                                         trigger->post_trigger_samples)
                                 : plan.describe())
         << std::endl;
  }
  void warning([[maybe_unused]] uint32_t device, const acquisition::AcquireWarning& warning) override {
    out_ << "warning: " << warning.text << std::endl;
  }
  void propertiesSet([[maybe_unused]] uint32_t device, std::string_view driver_device_id,
                     const std::vector<ipc::props::PropertyValue>& values) override {
    out_ << "set on '" << driver_device_id << "': " << describeAnalyzerSettings(values, session_) << std::endl;
  }
  void started([[maybe_unused]] uint32_t device, std::string_view driver_device_id, [[maybe_unused]] uint64_t capture_id) override {
    out_ << "capture started on '" << driver_device_id << "'" << std::endl;
    status_line_.emplace(terminal_, status_columns_, status_interval_ms_);
  }
  bool wantsProgress() const override { return status_line_.has_value() && status_line_->enabled(); }
  void progress([[maybe_unused]] uint32_t device, uint64_t now_ms, const acquisition::Progress& progress) override {
    if (status_line_ && status_line_->due(now_ms)) status_line_->draw(now_ms, formatStatusLine(progress));
  }
  void waitEnded([[maybe_unused]] uint32_t device) override {
    if (status_line_) status_line_->clear();
  }
  void ringPeak([[maybe_unused]] uint32_t device, uint64_t peak_slots_in_use, uint32_t slot_count) override {
    namespace pd = bitoscope::capture::plan_detail;
    out_ << "ring: peak " << pd::withThousands(peak_slots_in_use) << " of " << pd::withThousands(slot_count)
         << " slots in use" << std::endl;
  }
  void stopped([[maybe_unused]] uint32_t device) override { out_ << "capture stopped" << std::endl; }
  void retrying([[maybe_unused]] uint32_t device, const acquisition::AcquireRetry& retry) override {
    if (err_ == nullptr) return;
    *err_ << "bitoscope_cli: start-up loss: " << retry.lost << "; capture id "
          << acquisition::formatCaptureId(retry.old_capture_id) << " -> "
          << acquisition::formatCaptureId(retry.new_capture_id) << "; retrying (attempt " << retry.attempt << " of "
          << retry.attempts_allowed << ")" << std::endl;
  }
  void completed([[maybe_unused]] uint32_t device, const bitoscope::capture::CaptureSummary& summary,
                 const bitoscope::capture::CapturePlan& plan,
                 const bitoscope::capture::CaptureSession& session,
                 const std::optional<bitoscope::capture::Shortfall>& shortfall) override {
    if (shortfall.has_value()) {
      acquire_detail::reportShort(out_, summary, plan, session);
    } else {
      acquire_detail::report(out_, summary, plan, session);
    }
  }

 private:
  std::ostream& out_;
  std::ostream* err_;
  TerminalLine* terminal_;
  std::optional<uint32_t> status_columns_;
  uint64_t status_interval_ms_;
  const bitoscope::host::pipe::DriverDevice& session_;
  std::optional<StatusLine> status_line_;
};

struct BuiltRequest {
  acquisition::AcquireRequest request;
  acquisition::SessionRequest session;
  std::optional<std::string> note;
};

void printStepCounts(std::ostream& err, const bitoscope::capture::CaptureSession& capture) {
  if (capture.triggerSampleIndex().has_value() || capture.chunksReceived() == 0) return;
  const std::vector<uint64_t> reached = capture.triggerReached();
  if (reached.size() > 1) err << "bitoscope_cli: " << trigger_row::reachedText(reached) << std::endl;
}

std::expected<BuiltRequest, std::string> requestWithoutDevice(const CliOptions& opts, uint32_t samples_per_window) {
  BuiltRequest built;
  acquisition::AcquireRequest& request = built.request;
  request.channel_mask = opts.channel_mask;
  request.sample_rate_milli_hz = opts.sample_rate_milli_hz;
  request.total_samples = opts.total_samples;
  request.pack_workers = opts.pack_workers;
  request.clearing_workers = opts.clearing_workers;
  request.ring_mib = opts.ring_mib;
  built.session.memory_policy = opts.memory == MemoryStrategy::Whole ? bitoscope::capture::AllocationPolicy::Whole
                                                                     : bitoscope::capture::AllocationPolicy::Chunked;
  built.session.memory_budget_bytes = opts.memory_budget_bytes;
  built.session.reserve_bytes = opts.reserve_bytes;
  built.session.start_retries = opts.start_retries;
  built.session.keep_on_memory_full = opts.on_memory_full == OnMemoryFull::Keep;

  if (opts.trigger.has_value()) {
    auto sizes = triggerSizesOf(opts, samples_per_window);
    if (!sizes) return std::unexpected(sizes.error());
    built.note = sizes->note;

    std::vector<std::string> names(32);
    for (const Channel& channel : opts.channels) names[channel.index] = channel.name;
    bitoscope::trigger::TriggerRequest spec{
        opts.trigger->row ? *opts.trigger->row : bitoscope::trigger::rowFromMatches(opts.trigger->matches, names),
        sizes->pre, sizes->post, opts.trigger->timeout_s, opts.trigger->vocabularies};
    request.trigger = std::move(spec);
  }
  return built;
}

std::expected<BuiltRequest, std::string> buildRequest(const CliOptions& opts,
                                                      const bitoscope::host::pipe::DriverDevice& session,
                                                      bitoscope::host::FacetTransport& transport,
                                                      const AcquireSeams& seams) {
  if (auto target = checkOutputTarget(opts); !target) return std::unexpected(target.error());

  auto la = acquisition::makeLaClient(session, transport, seams.for_test.min_la_version);
  if (!la) return std::unexpected(la.error());
  if (auto ceiling = checkRateCeiling(opts.sample_rate_milli_hz, opts.channel_mask, la->capabilities());
      !ceiling) {
    return std::unexpected(ceiling.error());
  }

  auto settings = readAnalyzerSettings(opts.configure, session);
  if (!settings) return std::unexpected(settings.error());

  auto built = requestWithoutDevice(opts, seams.samples_per_window);
  if (built) built->request.properties = std::move(*settings);
  return built;
}

}

namespace {

constexpr bitoscope::capture::ProgramWords kCommandLineWords{
    .shorter_pre_trigger = "shorter pre-trigger (--pre-samples, --pre-time or --capture-ratio)",
    .larger_budget = "larger --memory-budget",
    .smaller_reserve = "smaller --reserve",
    .fewer_packers = "fewer --pack-workers",
    .smaller_ring = "smaller --ring-mib",
    .trigger_timeout = "--trigger-timeout"};

AcquireSeams inCommandLineWords(AcquireSeams seams) {
  seams.words = kCommandLineWords;
  return seams;
}

}

std::expected<void, std::string> checkTriggerDecoders(const CliOptions& opts, const AcquireSeams& seams) {
  const auto built = requestWithoutDevice(opts, seams.samples_per_window);
  if (!built) return std::unexpected(built.error());
  return acquisition::checkDecodersBeforeStart(built->request, seams);
}

std::expected<void, std::string> checkStart(const CliOptions& opts,
                                            const bitoscope::host::pipe::DriverDevice& session,
                                            bitoscope::host::FacetTransport& transport, const AcquireSeams& seams) {
  const auto built = buildRequest(opts, session, transport, seams);
  if (!built) return std::unexpected(built.error());
  if (const auto decoders = acquisition::checkDecodersBeforeStart(built->request, seams); !decoders) {
    return std::unexpected(decoders.error());
  }
  const auto checked = acquisition::checkMemoryBeforeStart(built->request, built->session, inCommandLineWords(seams));
  if (!checked) return std::unexpected(checked.error());
  return {};
}

std::expected<acquisition::AcquireResult, std::string> runAcquire(const CliOptions& opts,
                                                                  const bitoscope::host::pipe::DriverDevice& session,
                                                                  bitoscope::host::FacetTransport& transport,
                                                                  std::ostream& out, AcquireSeams& seams) {
  const auto built = buildRequest(opts, session, transport, seams);
  if (!built) return std::unexpected(built.error());
  if (built->note) out << *built->note << std::endl;
  std::optional<uint32_t> status_columns;
  if (!opts.quiet && seams.terminal != nullptr && seams.stderr_columns) status_columns = seams.stderr_columns();
  CliAcquisitionEvents events(out, seams.err, seams.terminal, status_columns, seams.for_test.progress_interval_ms, session);
  std::shared_ptr<bitoscope::capture::CaptureSession> last;
  AcquireSeams watched = inCommandLineWords(seams);
  watched.on_session = [&last, &seams](std::shared_ptr<bitoscope::capture::CaptureSession> current) {
    if (current) last = current;
    if (seams.on_session) seams.on_session(std::move(current));
  };
  const acquisition::SessionDevice device{session, transport, built->request, seams.driver_closed, seams.device_lost,
                                          seams.capture_ended};
  auto acquired = acquisition::acquire(device, built->session, watched, events);
  if (!acquired && last && seams.err != nullptr) printStepCounts(*seams.err, *last);
  return acquired;
}

std::expected<acquisition::AcquireResult, std::string> checkCaptureAfterUpdate(
    CliOptions request, const bitoscope::host::pipe::DriverDevice& session, bitoscope::host::FacetTransport& transport,
    std::ostream& out, AcquireSeams& seams) {
  auto acquired = runAcquire(request, session, transport, out, seams);
  if (!acquired) return acquired;
  if (acquired->shortfall || acquired->summary.stored_samples != request.total_samples) {
    return std::unexpected(std::format("captured {} of {} samples", capture::plan_detail::withThousands(acquired->summary.stored_samples),
                                       capture::plan_detail::withThousands(request.total_samples)));
  }
  return acquired;
}

}
