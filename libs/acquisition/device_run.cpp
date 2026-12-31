/*
 * SPDX-License-Identifier: MIT
 */

#include "device_run.h"

#include <format>
#include <utility>

#include "ring_layout.h"
#include "capture_planning.h"
#include "free_worker.h"
#include "outcome_texts.h"
#include "raw_capture_buffer.h"
#include "ring_config.h"
#include "start_messages.h"

namespace bitoscope::acquisition {

using capture::CaptureStatus;
using capture::FailureKind;

namespace {

bool driverHasEnded(const SessionDevice& device) noexcept {
  try {
    return device.driver_closed && device.driver_closed().has_value();
  } catch (...) {
    return true;
  }
}

std::unexpected<AttemptError> attemptFailed(std::string message) { return std::unexpected(AttemptError{std::move(message)}); }

bool failedBeforeFirstChunk(const capture::CaptureFailure& failure, const capture::CaptureSession& capture) {
  return (failure.kind == FailureKind::Dropped || failure.kind == FailureKind::EndedEarly) && capture.chunksReceived() == 0;
}

std::string couldNotReuseMemory(const std::string& why) { return std::format("could not reuse capture memory: {}", why); }

}

DeviceRun::DeviceRun(const SessionDevice& device, uint32_t index, const SessionRequest& session, const AcquisitionSeams& seams,
                     AcquisitionEvents& events)
    : device_(device), index_(index), session_(session), seams_(seams), events_(events),
      memory_(device.request, session, seams) {}

DeviceRun::UserRequests::UserRequests(const AcquisitionSeams& seams, const SessionDevice& device,
                                      capture::CaptureSession& capture)
    : abandon_(seams.abandon, [&capture] { capture.requestStop(); }),
      stop_(seams.stop, [&capture, &device] {
        if (!driverHasEnded(device)) capture.requestKeepStop();
      }) {}

DeviceRun::Done DeviceRun::askDecoders() {
  auto asked = AskedDecoders::ask(device_.request, seams_);
  if (!asked) return std::unexpected(asked.error());
  decoders_ = std::move(*asked);
  return {};
}

DeviceRun::Done DeviceRun::waitUntilDecodersChecked() {
  const auto needs = decoders_.waitChecked(seams_);
  if (!needs) return std::unexpected(needs.error());
  needs_ = *needs;
  return {};
}

DeviceRun::Done DeviceRun::prepare() {
  const AcquireRequest& asked = device_.request;
  auto plan = planCapture(asked, seams_, needs_);
  if (!plan) return std::unexpected(plan.error());
  plan_ = *plan;
  memory_.plannedFor(*plan_, needs_);

  auto la = makeLaClient(device_.device, device_.transport, seams_.for_test.min_la_version);
  if (!la) return std::unexpected(la.error());
  la_.emplace(std::move(*la));
  if (auto ring_ok = requireBulkRing(device_.device, *la_); !ring_ok) return ring_ok;
  if (auto sized = memory_.sizeRing(); !sized) return sized;

  request_ = host::pipe::CaptureRequest{
      .sample_rate_milli_hz = asked.sample_rate_milli_hz,
      .channel_mask = asked.channel_mask,
      .sample_limit = asked.trigger.has_value() ? uint64_t{0} : asked.total_samples,
      .mode = ipc::la::AcquisitionMode::streaming};
  if (!takeNewCaptureId()) return std::unexpected(noCaptureIdMessage());
  if (auto checked = la_->check(request_); !checked) return std::unexpected(couldNotStartCapture(id(), checked.error()));
  return {};
}

bool DeviceRun::takeNewCaptureId() {
  request_.capture_id = seams_.new_capture_id ? seams_.new_capture_id() : uint64_t{0};
  return request_.capture_id != 0;
}

DeviceRun::Done DeviceRun::setOwnProperties() {
  const auto& values = device_.request.properties;
  if (values.empty()) return {};
  auto set = device_.transport.setProperties(id(), host::pipe::kLaAcquisitionFacetName, values);
  if (!set) return std::unexpected(propertiesNotSet(id(), set.error()));
  events_.propertiesSet(index_, id(), values);
  return {};
}

DeviceRun::Done DeviceRun::setOtherProperties() {
  for (const auto& [facet, values] : device_.request.other_facet_properties) {
    if (values.empty()) continue;
    auto set = device_.transport.setProperties(id(), facet, values);
    if (!set) return std::unexpected(propertiesNotSet(facet, set.error()));
    events_.propertiesSet(index_, id(), values);
  }
  return {};
}

DeviceRun::Done DeviceRun::renewDecoders() {
  if (!decoders_.empty() || needs_.historySamples == 0) return {};
  if (auto asked = askDecoders(); !asked) return asked;
  if (auto checked = decoders_.waitChecked(seams_); !checked) return std::unexpected(checked.error());
  return startDecoders();
}

std::expected<DeviceRun::Session, std::string> DeviceRun::makeSession() {
  const AcquireRequest& asked = device_.request;
  auto buffer = capture::RawCaptureBuffer::create(memory_.take(), asked.pyramid);
  if (!buffer) return std::unexpected(std::format("could not set up capture buffer: {}", buffer.error()));
  capture::SessionConfig config;
  config.inactivity_timeout_ms = seams_.inactivity_timeout_ms;
  config.now_ms = seams_.now_ms;
  config.capture_id = request_.capture_id;
  config.driver_device_id = id();
  config.trigger = asked.trigger;
  config.device_channels = capturedChannels(asked.channel_mask);
  config.trigger_lag_samples = needs_.historySamples;
  config.trigger_sources = decoders_.sources();
  config.trigger_kept_bytes_for_test = seams_.for_test.trigger_kept_bytes;
  config.pack_workers = memory_.packWorkers();
  config.live_tail = asked.live_tail;
  config.memory = memory_.account();
  config.block_supply = memory_.supplyWhileCapturing();
  auto made = capture::CaptureSession::create(std::move(*buffer), std::move(config));
  if (!made) return std::unexpected(std::format("could not set up capture session: {}", made.error()));
  return free_worker::sharedFreedElsewhere(std::move(*made));
}

DeviceRun::Done DeviceRun::start() {
  auto made = makeSession();
  if (!made) return std::unexpected(made.error());
  Session capture = std::move(*made);
  show(capture);
  auto requests = std::make_unique<UserRequests>(seams_, device_, *capture);

  auto ring = AttemptRing::start(seams_.create_ring, memory_.ring(), request_.capture_id, capture);
  if (!ring) {
    show(nullptr);
    return std::unexpected(couldNotSetUpRing(id(), ring.error()));
  }
  host::pipe::CaptureRequest with_ring = request_;
  with_ring.bulk_ring_name = (*ring)->name();
  owes_stop_ = true;
  if (auto started = la_->start(with_ring); !started) {
    owes_stop_ = false;
    ring->reset();
    show(nullptr);
    return std::unexpected(couldNotStartCapture(id(), started.error()));
  }
  capture_ = std::move(capture);
  requests_ = std::move(requests);
  ring_ = std::move(*ring);
  last_progress_ms_.reset();
  capture_->deviceStarted();
  ring_->removeNames();
  events_.started(index_, id(), request_.capture_id);
  if (memory_.account()) memory_.account()->holdsRing(ringMappingBytes(memory_.ring()).value_or(0));
  return {};
}

void DeviceRun::show(Session session) const {
  if (seams_.on_session) seams_.on_session(std::move(session));
}

DeviceRun::Done DeviceRun::stopDevice() {
  auto stopped = la_->stop();
  owes_stop_ = false;
  return stopped;
}

void DeviceRun::endRing() {
  if (!ring_) return;
  ring_->end();
  if (memory_.account()) memory_.account()->holdsRing(0);
  events_.ringPeak(index_, ring_->peakSlotsInUse(), ring_->slotCount());
  ring_.reset();
}

void DeviceRun::endDecoders(capture::CaptureSession& capture) {
  const bool used = capture.triggerSourcesUsed();
  capture.letTriggerSourcesGo();
  if (used) decoders_.letGo();
}

std::optional<std::string> DeviceRun::driverGone() const {
  return device_.driver_closed ? device_.driver_closed() : std::nullopt;
}

bool DeviceRun::isKept(CaptureStatus end) const {
  return end == CaptureStatus::Complete || end == CaptureStatus::Stopped ||
         (end == CaptureStatus::Full && session_.keep_on_memory_full);
}

void DeviceRun::hearDriverEnd() {
  if (!gone_) {
    gone_ = driverGone();
    if (gone_) slots_left_by_driver_ = ring_->slotsWritten();
  }
  if (slots_left_by_driver_ && ring_->slotsRead() >= *slots_left_by_driver_) {
    slots_left_by_driver_.reset();
    capture_->sourceEnded();
  }
}

void DeviceRun::stopWithSession(const DeviceRun& full) {
  if (stopped_for_ || gone_ || seams_.abandon.stop_requested() || seams_.stop.stop_requested()) return;
  stopped_for_ = StoppedFor{full.index(), full.id()};
  capture_->requestSessionStop();
}

void DeviceRun::tellProgress(uint64_t now_ms) {
  if (last_progress_ms_ && now_ms - *last_progress_ms_ < seams_.for_test.progress_interval_ms) return;
  const capture::CaptureProgress progress = capture_->progress();
  Progress figures;
  figures.arrived_samples = progress.arrived_samples;
  figures.stored_samples = progress.stored_samples;
  figures.requested_samples = progress.requested_samples;
  figures.memory_used_bytes = progress.memory_used_bytes;
  figures.memory_bytes = progress.memory_bytes;
  figures.ring_slots_in_use = ring_->slotsInUse();
  figures.ring_slots = ring_->slotCount();
  figures.triggered = trigger().has_value();
  figures.counts = progress.counts;
  if (progress.armed) {
    figures.armed = Progress::Armed{progress.armed_ms, progress.history_complete, trigger() ? trigger()->timeout_s : 0};
  }
  events_.progress(index_, now_ms, figures);
  last_progress_ms_ = now_ms;
}

std::expected<void, AttemptError> DeviceRun::finish() {
  auto finished = finishAttempt();
  if (!finished) addWhatDriverSaid(finished.error());
  return finished;
}

std::expected<void, AttemptError> DeviceRun::finishAttempt() {
  Session capture = std::move(capture_);
  const std::unique_ptr<UserRequests> requests = std::move(requests_);
  if (auto ended = endStream(*capture); !ended) return ended;
  if (const auto failure = capture->failure()) {
    show(nullptr);
    (void)capture->finish();
    return giveUpAttempt(*capture, errorOf(*failure, *capture));
  }

  show(nullptr);
  const auto summary = capture->finish();
  if (!summary) return attemptFailed(std::format("could not finish capture: {}", summary.error()));
  if (trigger()) events_.stepCounts(index_, capture->progress().counts);
  if (const auto failure = capture->failure()) {
    return attemptFailed(std::format("capture failed and nothing was saved - {}{}", failure->message,
                                     describeTally(*capture, captureId())));
  }
  if (!isKept(summary->end)) return giveUpAttempt(*capture, errorOf(*summary, *capture));

  auto shortfall = shortfallOf(*summary, *capture);
  if (!shortfall) return attemptFailed(shortfall.error() + describeTally(*capture, captureId()));
  result_ = resultOf(*summary, std::move(capture));
  result_->shortfall = std::move(*shortfall);
  return {};
}

std::expected<void, AttemptError> DeviceRun::endStream(capture::CaptureSession& capture) {
  const CaptureStatus before = capture.status();
  if (!gone_) gone_ = driverGone();
  const Done stopped = gone_ ? Done() : stopDevice();
  endRing();
  endDecoders(capture);
  const bool end_may_show_only_now = !stopped;
  if (end_may_show_only_now) gone_ = driverGone();
  if (gone_) {
    const bool kept_without_driver = isKept(before) || isKept(capture.status());
    if (!kept_without_driver) {
      show(nullptr);
      return attemptFailed(describeDriverEnd(capture, before, *gone_));
    }
    not_stopped_ = stopNotConfirmed(id(), *gone_);
  } else if (!stopped) {
    not_stopped_ = mayStillBeRunning(id(), stopped.error());
  } else {
    events_.stopped(index_);
  }
  return {};
}

AttemptError DeviceRun::errorOf(const capture::CaptureFailure& failure, const capture::CaptureSession& capture) const {
  AttemptError error{std::format("capture failed and nothing was saved - {}{}", failure.message,
                                 describeTally(capture, captureId())),
                     failure.kind, failure.lost_samples};
  if (failedBeforeFirstChunk(failure, capture)) {
    error.source_before_first_chunk = true;
    error.source_message = failure.message;
  }
  if (const auto lost = device_.device_lost ? device_.device_lost() : std::nullopt) {
    error.device_lost = true;
    if (!error.message.contains(*lost)) error.message += std::format(" (device is gone: {})", *lost);
  }
  return error;
}

AttemptError DeviceRun::errorOf(const capture::CaptureSummary& summary, capture::CaptureSession& capture) const {
  const std::optional<TriggerTimeout> trigger_timeout =
      trigger() && capture.triggerTimedOut()
          ? std::optional<TriggerTimeout>({trigger()->timeout_s, seams_.words.trigger_timeout})
          : std::nullopt;
  AttemptError error{describeEarlyEnd(summary, *plan_, seams_.inactivity_timeout_ms, trigger_timeout,
                                      capture.triggerUnanswered(), capture.triggerToldAfterEnd()) +
                     describeTally(capture, captureId())};
  error.no_data = capture.timedOutBeforeFirstChunk();
  if (const auto lost = device_.device_lost ? device_.device_lost() : std::nullopt) {
    error.device_lost = true;
    error.message += std::format(" (device is gone: {})", *lost);
  }
  return error;
}

std::unexpected<AttemptError> DeviceRun::giveUpAttempt(capture::CaptureSession& capture, AttemptError error) {
  if (error.isRetryable()) {
    auto returned = capture.releaseReservation();
    if (!returned) return attemptFailed(couldNotReuseMemory(returned.error()));
    memory_.giveBack(std::move(*returned));
  }
  return std::unexpected(std::move(error));
}

std::string DeviceRun::whyNothingStored(const capture::CaptureSession& capture) {
  if (stopped_for_) {
    const char* why = trigger()                        ? "its trigger had not fired"
                      : capture.chunksReceived() == 0 ? "no data had arrived from it"
                                                      : "none of it had been stored yet";
    return std::format("capture failed and nothing was saved - memory of device '{}' filled before this "
                       "device stored anything ({})",
                       stopped_for_->id, why);
  }
  events_.stoppedEmpty();
  const auto unanswered = capture.triggerUnanswered();
  const std::string why = unanswered  ? describeUnanswered(*unanswered)
                          : trigger() ? std::format("trigger that had not fired has nothing to keep{}",
                                                    addedText(capture.triggerToldAfterEnd()))
                                      : "no samples had arrived yet";
  return std::format("stopped by user before anything was captured ({}); nothing was saved", why);
}

std::expected<std::optional<capture::Shortfall>, std::string> DeviceRun::shortfallOf(const capture::CaptureSummary& summary,
                                                                                     const capture::CaptureSession& capture) {
  const auto endedEarly = [&] { return std::unexpected(describeEarlyEnd(summary, *plan_, seams_.inactivity_timeout_ms)); };
  if (summary.end == CaptureStatus::Complete) {
    if (summary.shortfall_samples != 0) return endedEarly();
    return std::nullopt;
  }
  if (summary.stored_samples == 0) {
    if (summary.end == CaptureStatus::Stopped) return std::unexpected(whyNothingStored(capture));
    return endedEarly();
  }
  auto shortfall = describeShortfall(summary, capture, trigger());
  if (!shortfall) return std::unexpected(shortfall.error());
  if (stopped_for_ && summary.end == CaptureStatus::Stopped) {
    shortfall->reason = capture::ShortReason::StoppedWithSession;
    shortfall->memory_full_device = stopped_for_->device;
  }
  return *shortfall;
}

AcquireResult DeviceRun::resultOf(const capture::CaptureSummary& summary, Session capture) const {
  AcquireResult result;
  result.summary = summary;
  result.session = std::move(capture);
  result.device = id();
  result.properties = device_.request.properties;
  result.other_facet_properties = device_.request.other_facet_properties;
  result.requested_samples = plan_->totalSamples();
  if (trigger()) {
    result.trigger_row = trigger()->row;
    result.requested_pre_trigger_samples = trigger()->pre_trigger_samples;
    result.requested_post_trigger_samples = trigger()->post_trigger_samples;
    result.requested_samples = trigger()->pre_trigger_samples + trigger()->post_trigger_samples;
  }
  return result;
}

void DeviceRun::addWhatDriverSaid(AttemptError& error) const {
  if (!device_.capture_ended) return;
  const auto said = device_.capture_ended(captureId());
  if (!said || said->reason == ipc::la::EndReason::sampleLimitReached || said->message.empty()) return;
  if (error.message.contains(said->message)) return;
  constexpr size_t kMostInRing = bulk_ring::kReasonBytes - 1;
  const std::string cut_by_ring = said->message.substr(0, kMostInRing);
  const size_t at = said->message.size() > kMostInRing ? error.message.find(cut_by_ring) : std::string::npos;
  if (at != std::string::npos) {
    error.message.replace(at, cut_by_ring.size(), said->message);
  } else {
    error.message += std::format(" (driver reported: {})", said->message);
  }
}

std::string DeviceRun::describeDriverEnd(capture::CaptureSession& capture, CaptureStatus before,
                                         const std::string& driver_end) const {
  std::string then = driver_end;
  if (const auto failure = capture.failure(); failure && failure->kind != FailureKind::EndedEarly) {
    then = std::format("{}, and {}", failure->message, driver_end);
  } else if (before == CaptureStatus::TimedOut) {
    then = std::format("{}, and {}", describeEnd(before, seams_.inactivity_timeout_ms), driver_end);
  }
  const auto summary = capture.finish();
  return summary ? describeCaptured(*summary, *plan_, then)
                 : std::format("capture failed and nothing was saved - {}", then);
}

DeviceRun::Done DeviceRun::stopForRestart() {
  const Session capture = std::move(capture_);
  const std::unique_ptr<UserRequests> requests = std::move(requests_);
  const CaptureStatus before = capture->status();
  capture->requestStop();
  events_.waitEnded(index_);
  std::optional<std::string> gone = driverGone();
  const Done stopped = gone ? Done() : stopDevice();
  endRing();
  endDecoders(*capture);
  show(nullptr);
  if (!stopped) gone = driverGone();
  if (gone) return std::unexpected(describeDriverEnd(*capture, before, *gone));
  if (!stopped) {
    (void)capture->finish();
    not_stopped_ = mayStillBeRunning(id(), stopped.error());
    return {};
  }
  events_.stopped(index_);
  if (auto finished = capture->finish(); !finished) {
    return std::unexpected(std::format("could not finish capture: {}", finished.error()));
  }
  const auto failure = capture->failure();
  const bool only_start_lost = !failure || failure->kind == FailureKind::StartUpLoss || failedBeforeFirstChunk(*failure, *capture);
  if (!only_start_lost) {
    return std::unexpected(std::format("capture failed and nothing was saved - {}{}", failure->message,
                                       describeTally(*capture, captureId())));
  }
  auto returned = capture->releaseReservation();
  if (!returned) return std::unexpected(couldNotReuseMemory(returned.error()));
  memory_.giveBack(std::move(*returned));
  return {};
}

DeviceRun::Done DeviceRun::reclaimForRestart() {
  const auto ended = std::exchange(result_, std::nullopt);
  auto returned = ended->session->releaseReservation();
  if (!returned) return std::unexpected(couldNotReuseMemory(returned.error()));
  memory_.giveBack(std::move(*returned));
  return {};
}

std::string DeviceRun::discard(bool one_of_several) {
  std::string told;
  if (!running()) {
    if (result_ && one_of_several) {
      using capture::ShortReason;
      const auto& shortfall = result_->shortfall;
      const char* how = !shortfall                                        ? "had completed"
                        : shortfall->reason == ShortReason::Memory        ? "had filled its memory"
                        : shortfall->reason == ShortReason::StoppedByUser ? "had been stopped by user"
                                                                          : "had stopped with session";
      told += std::format("; device '{}' {} and was discarded: {}", id(), how, describeStored(result_->session->progress()));
    }
    if (not_stopped_) told += std::format("; {}", *not_stopped_);
    return told;
  }
  const Session capture = std::move(capture_);
  requests_.reset();
  capture->requestStop();
  events_.waitEnded(index_);
  const Done stopped = stopDevice();
  endRing();
  endDecoders(*capture);
  if (stopped) events_.stopped(index_);
  show(nullptr);
  (void)capture->finish();
  if (one_of_several) {
    told += std::format("; device '{}' stopped and discarded: {}{}", id(), describeStored(capture->progress()),
                        describeTally(*capture, captureId()));
  }
  if (stopped) return told;
  if (const auto ended = driverGone()) return told + std::format("; on '{}' {}", id(), *ended);
  return told + std::format("; {}", mayStillBeRunning(id(), stopped.error()));
}

void DeviceRun::giveUp() noexcept {
  requests_.reset();
  if (capture_) capture_->requestStop();
  try {
    if (owes_stop_ && !gone_) (void)stopDevice();
  } catch (...) {
  }
  ring_.reset();
}

}
