/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <variant>
#include <vector>

#include "capture_run.h"
#include "device_link.h"
#include "generator_switch_off.h"
#include "gui_event_queue.h"
#include "live_capture_slot.h"
#include "opened_device.h"
#include "plugin_connection.h"
#include "run_capture.h"
#include "unfinished_write.h"

namespace bitoscope::gui_devices {

using PropertyValues = std::vector<bitoscope::ipc::props::PropertyValue>;

class DeviceQueue {
 public:
  using Open =
      std::function<std::expected<std::shared_ptr<bitoscope::host::DeviceLink>, bitoscope::host::OpenRefusal>(
          uint64_t opening, std::stop_token endWait)>;
  using Work = std::function<void(bitoscope::host::DeviceLink& link)>;
  using Failed = std::function<void(const std::string& why)>;

  DeviceQueue(std::string driver, std::string deviceId, Open open, bitoscope::gui_events::GuiEventQueue& events,
              bitoscope::gui_capture::AcquireSessionFn acquire = bitoscope::acquisition::acquireSession,
              std::chrono::milliseconds answerLimit = bitoscope::host::kDefaultRequestTimeout);
  ~DeviceQueue();
  DeviceQueue(const DeviceQueue&) = delete;
  DeviceQueue& operator=(const DeviceQueue&) = delete;

  void open();
  void openForFirmware();
  void giveBack();

  void change(uint64_t opening, std::string facet, PropertyValues values);
  void stopOutputs(uint64_t opening, bitoscope::gui_properties::StopOutputs stops);
  void leaveOutputsOff(uint64_t opening, std::string facet, PropertyValues off);

  void capture(uint64_t opening, bitoscope::gui_capture::CaptureRunSetup setup,
               std::shared_ptr<bitoscope::gui_capture::LiveCaptureSlot> slot);
  void endCapture(uint64_t run, bitoscope::gui_capture::RunEnding ending);

  void work(uint64_t opening, Work work, Failed failed);
  void writeFirmware(uint64_t opening, Work work, Failed failed);
  bool writesFirmware() const;

  void end();
  void endNow();
  bool ended() const;
  bool unused() const;

 private:
  using Clock = std::chrono::steady_clock;

  struct OpenAfresh {};
  struct OpenIfClosed {};
  struct GiveBack {};
  struct Change {
    uint64_t opening = 0;
    std::string facet;
    PropertyValues values;
    bool leaving = false;
  };
  struct Stops {
    uint64_t opening = 0;
    bitoscope::gui_properties::StopOutputs stops;
  };
  struct Capture {
    uint64_t opening = 0;
    bitoscope::gui_capture::CaptureRunSetup setup;
    std::shared_ptr<bitoscope::gui_capture::LiveCaptureSlot> slot;
  };
  struct Task {
    uint64_t opening = 0;
    Work work;
    Failed failed;
    std::shared_ptr<gui_events::UnfinishedWrite> firmware{};
  };
  using Entry = std::variant<OpenAfresh, OpenIfClosed, GiveBack, Change, Stops, Capture, Task>;

  struct Sent {
    uint64_t ticket = 0;
    uint64_t request = 0;
    std::string facet;
    std::shared_ptr<bitoscope::host::DeviceLink> link;
    Clock::time_point until;
  };

  void post(Entry entry);
  void run();
  void execute(Entry& entry);
  void execute(OpenAfresh&);
  void execute(OpenIfClosed&);
  void execute(GiveBack&);
  void execute(Change& change);
  void execute(Stops& stops);
  void execute(Capture& capture);
  void execute(Task& task);

  std::expected<bitoscope::host::OpenedDevice, bitoscope::host::OpenRefusal> openLink();
  void closeLink();
  std::shared_ptr<bitoscope::host::DeviceLink> linkFor(uint64_t opening) const;
  bool changeableDuringCapture(const std::string& facet, const std::string& id) const;
  std::optional<Change> takeChangeForCapture();
  void pauseInCapture(uint64_t ms);
  void answered(uint64_t ticket, bitoscope::host::DeviceLink::PropertiesAnswer answer);
  void giveUpOverdue(std::unique_lock<std::mutex>& lock);
  void refused(const std::string& facet, const std::string& reason);
  void waitForChange(std::unique_lock<std::mutex>& lock, std::optional<Clock::time_point> until);

  const std::string driver_;
  const std::string deviceId_;
  const std::string id_;
  const Open open_;
  bitoscope::gui_events::GuiEventQueue& events_;
  const bitoscope::gui_capture::AcquireSessionFn acquire_;
  const std::chrono::milliseconds answerLimit_;

  mutable std::mutex mutex_;
  std::condition_variable wake_;
  bool changed_ = false;
  bool ending_ = false;
  bool ended_ = false;
  std::stop_source endsNow_;
  bool active_ = false;
  bool writing_ = false;
  std::deque<Entry> entries_;
  std::optional<Sent> sent_;
  uint64_t tickets_ = 0;
  uint64_t runningId_ = 0;
  bool endingSeen_ = true;
  bitoscope::gui_capture::RunControl* running_ = nullptr;

  std::shared_ptr<bitoscope::host::DeviceLink> link_;
  std::shared_ptr<bitoscope::host::DeviceLink> former_;
  uint64_t opening_ = 0;
  bool openedForFirmware_ = false;

  std::thread thread_;
};

}
