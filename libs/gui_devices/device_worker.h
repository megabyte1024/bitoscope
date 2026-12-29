/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "device_host.h"
#include "device_queue.h"
#include "gui_event_queue.h"
#include "job_thread.h"

namespace bitoscope::gui_devices {

struct DeviceName {
  std::string driver;
  std::string deviceId;
  bool operator==(const DeviceName&) const = default;
};

class DeviceWorker {
 public:
  DeviceWorker(std::unique_ptr<DeviceHost> host, bitoscope::gui_events::GuiEventQueue& queue,
               bitoscope::gui_capture::AcquireSessionFn acquire = bitoscope::acquisition::acquireSession,
               std::chrono::milliseconds answerLimit = bitoscope::host::kDefaultRequestTimeout);
  ~DeviceWorker();
  DeviceWorker(const DeviceWorker&) = delete;
  DeviceWorker& operator=(const DeviceWorker&) = delete;

  void discover();

  void relist(std::string driver);

  void listAgain(std::string driver);

  DeviceQueue& device(std::string_view driver, std::string_view deviceId);
  std::size_t devices() const { return devices_.size(); }

  [[nodiscard]] bitoscope::gui_capture::CaptureRun capture(
      std::string_view driver, std::string_view deviceId, uint64_t opening, bitoscope::gui_capture::CaptureRunSetup setup,
      std::shared_ptr<bitoscope::gui_capture::LiveCaptureSlot> slot);

  std::optional<DeviceName> writesFirmware() const;

  void end();
  void endNow();
  std::vector<DeviceName> stillEnding() const;

  void waitIdle();

  void shutdown();

 private:
  using Key = std::pair<std::string, std::string>;

  void post(const std::string& driver, JobThread::Job job);
  void look(const std::string& driver);
  void list(const std::string& driver);
  void endLooking();
  void letGoUnused();
  bool stopping() const;

  std::unique_ptr<DeviceHost> host_;
  bitoscope::gui_events::GuiEventQueue& queue_;
  const bitoscope::gui_capture::AcquireSessionFn acquire_;
  const std::chrono::milliseconds answerLimit_;
  std::map<Key, std::unique_ptr<DeviceQueue>> devices_;
  mutable std::mutex mutex_;
  bool stopping_ = false;
  bool lookingEnded_ = false;
  std::map<std::string, std::unique_ptr<JobThread>, std::less<>> drivers_;
  JobThread finder_;
};

}
