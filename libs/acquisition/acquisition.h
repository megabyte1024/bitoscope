/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "arena_memory.h"
#include "capture_allocator.h"
#include "capture_plan.h"
#include "capture_session.h"
#include "capture_writer.h"
#include "facet_access.h"
#include "facet_client.h"
#include "host_ring.h"
#include "program_words.h"
#include "ipc_la_acquisition.h"
#include "ipc_properties.h"
#include "driver_device.h"
#include "progress.h"
#include "ring_config.h"
#include "source_maker.h"
#include "trigger_request.h"

namespace bitoscope::acquisition {

struct AcquireRequest {
  uint32_t channel_mask = 0;
  uint64_t sample_rate_milli_hz = 0;
  uint64_t total_samples = 0;
  std::optional<bitoscope::trigger::TriggerRequest> trigger;
  std::vector<ipc::props::PropertyValue> properties;
  std::map<std::string, std::vector<ipc::props::PropertyValue>> other_facet_properties;
  uint32_t pack_workers = 0;
  uint32_t clearing_workers = 1;
  uint64_t ring_mib = kDefaultRingMiB;
  bool pyramid = false;
  bool live_tail = false;
};

inline constexpr uint64_t kPollMs = 50;
inline constexpr uint64_t kProgressIntervalMs = 250;

struct AcquisitionTestLimits {
  uint64_t progress_interval_ms = kProgressIntervalMs;
  FacetVersion min_la_version = kMinLaAcquisitionVersionWithCaptureId;
  std::optional<RingGeometry> ring_geometry{};
  uint64_t arena_block_bytes = 0;
  std::optional<size_t> trigger_kept_bytes{};
  bitoscope::capture::ClearingThreads* clearing_threads = nullptr;
  std::optional<std::chrono::milliseconds> block_wait{};
};

struct AcquisitionSeams {
  bitoscope::capture::MemoryProbe& probe;
  bitoscope::capture::BlockSource& blocks;
  std::function<uint64_t()> now_ms{};
  std::function<void(uint64_t)> sleep_ms{};
  std::stop_token abandon{};
  std::stop_token stop{};
  std::function<void(std::shared_ptr<bitoscope::capture::CaptureSession>)> on_session{};
  uint64_t inactivity_timeout_ms = 5000;
  uint32_t samples_per_window = bitoscope::capture::kSamplesPerWindow;
  std::function<uint64_t()> new_capture_id = randomCaptureId;
  CreateRingFn create_ring = createHostRing;
  trigger_items::SourceMaker* trigger_decoders = nullptr;
  bitoscope::capture::ProgramWords words{};
  bitoscope::capture::ArenaPlannedFn on_memory_planned{};
  AcquisitionTestLimits for_test{};
};

struct AcquireResult {
  bitoscope::capture::CaptureSummary summary;
  std::shared_ptr<bitoscope::capture::CaptureSession> session;
  std::optional<bitoscope::capture::Shortfall> shortfall;
  uint64_t requested_samples = 0;
  std::optional<uint64_t> requested_pre_trigger_samples;
  std::optional<uint64_t> requested_post_trigger_samples;
  std::string device;
  std::vector<ipc::props::PropertyValue> properties;
  std::map<std::string, std::vector<ipc::props::PropertyValue>> other_facet_properties;
  std::optional<trigger_row::RowSpec> trigger_row;
};

struct AcquireWarning {
  enum class Kind {
    Memory,
    Floor,
    NotStopped,
  };
  Kind kind = Kind::Memory;
  std::string text;
  std::optional<uint64_t> floor_samples;
};

struct AcquireRetry {
  std::string lost;
  uint64_t old_capture_id = 0;
  uint64_t new_capture_id = 0;
  uint64_t attempt = 0;
  uint64_t attempts_allowed = 0;
  std::string device;
};

class AcquisitionEvents {
 public:
  virtual ~AcquisitionEvents() = default;

  virtual void planned([[maybe_unused]] uint32_t device, [[maybe_unused]] const bitoscope::capture::CapturePlan& plan,
                       [[maybe_unused]] const std::optional<bitoscope::trigger::TriggerRequest>& trigger) {}
  virtual void warning([[maybe_unused]] uint32_t device, [[maybe_unused]] const AcquireWarning& warning) {}
  virtual void propertiesSet([[maybe_unused]] uint32_t device, [[maybe_unused]] std::string_view driver_device_id,
                             [[maybe_unused]] const std::vector<ipc::props::PropertyValue>& values) {}
  virtual void started([[maybe_unused]] uint32_t device, [[maybe_unused]] std::string_view driver_device_id,
                       [[maybe_unused]] uint64_t capture_id) {}
  virtual bool wantsProgress() const { return false; }
  virtual void progress([[maybe_unused]] uint32_t device, [[maybe_unused]] uint64_t now_ms,
                        [[maybe_unused]] const Progress& progress) {}
  virtual void stepCounts([[maybe_unused]] uint32_t device,
                          [[maybe_unused]] const bitoscope::trigger_row::StepCounts& counts) {}
  virtual void waitEnded([[maybe_unused]] uint32_t device) {}
  virtual void ringPeak([[maybe_unused]] uint32_t device, [[maybe_unused]] uint64_t peak_slots_in_use,
                        [[maybe_unused]] uint32_t slot_count) {}
  virtual void stopped([[maybe_unused]] uint32_t device) {}
  virtual void stoppedEmpty() {}
  virtual void retrying([[maybe_unused]] uint32_t device, [[maybe_unused]] const AcquireRetry& retry) {}
  virtual void completed([[maybe_unused]] uint32_t device,
                         [[maybe_unused]] const bitoscope::capture::CaptureSummary& summary,
                         [[maybe_unused]] const bitoscope::capture::CapturePlan& plan,
                         [[maybe_unused]] const bitoscope::capture::CaptureSession& session,
                         [[maybe_unused]] const std::optional<bitoscope::capture::Shortfall>& shortfall) {}
};

struct SessionDevice {
  const bitoscope::host::pipe::DriverDevice& device;
  bitoscope::host::FacetTransport& transport;
  AcquireRequest request;
  std::function<std::optional<std::string>()> driver_closed;
  std::function<std::optional<std::string>()> device_lost;
  std::function<std::optional<ipc::la::CaptureEnded>(uint64_t capture_id)> capture_ended;
};

struct MemoryPromise {
  uint64_t budget_bytes = 0;
  uint32_t pack_workers = 0;
};

struct SessionRequest {
  bitoscope::capture::AllocationPolicy memory_policy = bitoscope::capture::AllocationPolicy::Chunked;
  std::optional<uint64_t> memory_budget_bytes;
  std::optional<uint64_t> reserve_bytes;
  bool keep_on_memory_full = true;
  uint32_t start_retries = 2;
  std::optional<MemoryPromise> promised{};
};

struct SessionResult {
  std::vector<AcquireResult> devices;
};

struct MemoryCheck {
  enum class Answer {
    Fits,
    Warn,
  };
  Answer answer = Answer::Fits;
  std::optional<uint64_t> floor_samples;
  std::string text;
  uint64_t needed_bytes = 0;
  MemoryPromise promise;
};

std::expected<MemoryCheck, std::string> checkMemoryBeforeStart(const AcquireRequest& request,
                                                               const SessionRequest& session,
                                                               const AcquisitionSeams& seams);

std::expected<void, std::string> checkDecodersBeforeStart(const AcquireRequest& request, const AcquisitionSeams& seams);

std::expected<SessionResult, std::string> acquireSession(std::span<const SessionDevice> devices,
                                                         const SessionRequest& session, const AcquisitionSeams& seams,
                                                         AcquisitionEvents& events);

std::expected<AcquireResult, std::string> acquire(const SessionDevice& device, const SessionRequest& session,
                                                  const AcquisitionSeams& seams, AcquisitionEvents& events);

std::string formatCaptureId(uint64_t id);

namespace detail {

struct TriggerTimeout {
  uint64_t seconds = 0;
  std::string_view setting;
};

std::string describeEnd(bitoscope::capture::CaptureStatus end, uint64_t inactivity_timeout_ms,
                        std::optional<TriggerTimeout> trigger_timeout = std::nullopt,
                        const std::optional<std::string>& unanswered = std::nullopt,
                        const std::optional<std::string>& told_after_end = std::nullopt);

std::string describeEarlyEnd(const bitoscope::capture::CaptureSummary& summary,
                             const bitoscope::capture::CapturePlan& plan, uint64_t inactivity_timeout_ms,
                             std::optional<TriggerTimeout> trigger_timeout = std::nullopt,
                             const std::optional<std::string>& unanswered = std::nullopt,
                             const std::optional<std::string>& told_after_end = std::nullopt);

std::optional<std::string> describeUntriggeredMemory(uint64_t samples_floor,
                                                     const bitoscope::capture::CapturePlan& plan,
                                                     bool taken_as_it_grows = false);

std::expected<bitoscope::capture::Shortfall, std::string> describeShortfall(
    const bitoscope::capture::CaptureSummary& summary, const bitoscope::capture::CaptureSession& capture,
    const std::optional<bitoscope::trigger::TriggerRequest>& trigger);

}

}
