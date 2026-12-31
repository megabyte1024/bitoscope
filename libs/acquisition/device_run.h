/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>

#include "acquisition.h"
#include "asked_decoders.h"
#include "attempt_error.h"
#include "capture_plan.h"
#include "capture_session.h"
#include "device_memory.h"
#include "la_pipe_client.h"
#include "ring_pump.h"
#include "source_maker.h"

namespace bitoscope::acquisition {

class DeviceRun {
 public:
  using Done = std::expected<void, std::string>;

  DeviceRun(const SessionDevice& device, uint32_t index, const SessionRequest& session, const AcquisitionSeams& seams,
            AcquisitionEvents& events);
  DeviceRun(const DeviceRun&) = delete;
  DeviceRun& operator=(const DeviceRun&) = delete;

  uint32_t index() const { return index_; }
  const std::string& id() const { return device_.device.driver_device_id; }
  const capture::CapturePlan& plan() const { return *plan_; }
  const std::optional<trigger::TriggerRequest>& trigger() const { return device_.request.trigger; }
  uint64_t captureId() const { return request_.capture_id; }
  DeviceMemory& memory() { return memory_; }

  Done askDecoders();
  Done waitUntilDecodersChecked();
  Done prepare();
  Done setOwnProperties();
  Done setOtherProperties();
  Done startDecoders() { return decoders_.start(seams_); }

  Done start();
  bool running() const { return capture_ != nullptr; }
  void hearDriverEnd();
  bool captureEnded() { return capture_->status() != capture::CaptureStatus::Running; }
  void stopWithSession(const DeviceRun& full);
  void tellProgress(uint64_t now_ms);

  std::expected<void, AttemptError> finish();
  const std::optional<AcquireResult>& result() const { return result_; }
  AcquireResult takeResult() { return std::move(*result_); }
  const std::optional<std::string>& notStopped() const { return not_stopped_; }

  Done stopForRestart();
  Done reclaimForRestart();
  bool takeNewCaptureId();
  Done renewDecoders();
  void forgetSessionStop() { stopped_for_.reset(); }

  std::string discard(bool one_of_several);
  void giveUp() noexcept;

 private:
  class UserRequests {
   public:
    UserRequests(const AcquisitionSeams& seams, const SessionDevice& device, capture::CaptureSession& capture);

   private:
    std::stop_callback<std::function<void()>> abandon_;
    std::stop_callback<std::function<void()>> stop_;
  };

  struct StoppedFor {
    uint32_t device = 0;
    std::string id;
  };

  using Session = std::shared_ptr<capture::CaptureSession>;

  std::expected<Session, std::string> makeSession();
  void show(Session session) const;
  Done stopDevice();
  void endRing();
  void endDecoders(capture::CaptureSession& capture);
  std::optional<std::string> driverGone() const;
  bool isKept(capture::CaptureStatus end) const;

  std::expected<void, AttemptError> finishAttempt();
  std::expected<void, AttemptError> endStream(capture::CaptureSession& capture);
  AttemptError errorOf(const capture::CaptureFailure& failure, const capture::CaptureSession& capture) const;
  AttemptError errorOf(const capture::CaptureSummary& summary, capture::CaptureSession& capture) const;
  std::unexpected<AttemptError> giveUpAttempt(capture::CaptureSession& capture, AttemptError error);
  std::expected<std::optional<capture::Shortfall>, std::string> shortfallOf(const capture::CaptureSummary& summary,
                                                                            const capture::CaptureSession& capture);
  std::string whyNothingStored(const capture::CaptureSession& capture);
  AcquireResult resultOf(const capture::CaptureSummary& summary, Session capture) const;
  void addWhatDriverSaid(AttemptError& error) const;
  std::string describeDriverEnd(capture::CaptureSession& capture, capture::CaptureStatus before,
                                const std::string& driver_end) const;

  const SessionDevice& device_;
  const uint32_t index_;
  const SessionRequest& session_;
  const AcquisitionSeams& seams_;
  AcquisitionEvents& events_;

  std::optional<capture::CapturePlan> plan_;
  AskedDecoders decoders_;
  trigger_items::SourceNeeds needs_;
  DeviceMemory memory_;
  std::optional<host::pipe::LaAcquisitionClient> la_;
  host::pipe::CaptureRequest request_;

  Session capture_;
  std::unique_ptr<UserRequests> requests_;
  std::unique_ptr<AttemptRing> ring_;
  bool owes_stop_ = false;
  std::optional<uint64_t> last_progress_ms_;
  std::optional<StoppedFor> stopped_for_;
  std::optional<std::string> gone_;
  std::optional<uint64_t> slots_left_by_driver_;

  std::optional<std::string> not_stopped_;
  std::optional<AcquireResult> result_;
};

}
