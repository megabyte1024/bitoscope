/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <device_events.h>
#include <device_queue.h>
#include <file_worker.h>
#include <firmware_update_model.h>
#include <gui_event_queue.h>
#include <logger.h>
#include <session_list.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "devices.h"
#include "platform_services.h"

namespace bitoscope::gui {

class FirmwareWindow {
 public:
  struct Parts {
    PlatformServices& platform;
    log::Logger& logger;
    gui_events::GuiEventQueue& events;
    gui_file_work::FileWorker& files;
    gui_session::SessionList& sessions;
    Devices& devices;
  };

  explicit FirmwareWindow(const Parts& parts);
  FirmwareWindow(const FirmwareWindow&) = delete;
  FirmwareWindow& operator=(const FirmwareWindow&) = delete;

  const gui_devices::DeviceEvents& listener() const { return listener_; }
  void onFacetEvent(std::string_view driverDeviceId, const ipc::FacetEvent& event) {
    board_.onFacetEvent(driverDeviceId, event);
  }

  void open();
  void close();
  bool update(bool programCloses);
  bool draw(bool dark, const std::function<void()>& drawQuestions);

 private:
  enum class Page { ChooseDevice, Opening, Update };
  enum class Step { ChooseDevice, ChooseFile, Install };

  struct LastResult {
    ipc::firmware::Finished finished;
    bool leftUpdateMode = false;
  };

  struct State {
    Page page = Page::ChooseDevice;
    std::size_t pickedIndex = 0;
    std::string driver;
    std::string deviceId;
    std::string deviceName;
    bool held = false;
    bool flaggedUpdating = false;
    bool browse = false;
    bool runPage = false;
    bool leavingUpdateMode = false;
    std::optional<LastResult> lastResult;
    std::string error;
    std::array<char, 1024> path{};
    std::unique_ptr<gui_firmware::FirmwareUpdateModel> model;
    gui_firmware::Stage seenStage = gui_firmware::Stage::Idle;
  };

  struct Candidate {
    std::string driver;
    std::string deviceId;
    std::string label;
    bool capturing = false;
  };

  struct Frame {
    gui_firmware::ModelView view;
    Step step = Step::ChooseDevice;
    std::vector<Candidate> candidates;
    bool canPickDevice = false;
    bool dark = false;

    bool checking() const;
    bool updating() const { return view.stage == gui_firmware::Stage::Running; }
    bool finished() const { return view.stage == gui_firmware::Stage::Finished; }
  };

  gui_devices::DeviceQueue* queueOfDevice();
  void beginHold();
  void endHold();
  void openDevice(const Candidate& picked);
  void leaveDevice();
  void deviceOpened(std::string_view driverDeviceId, const gui_devices::DeviceEvents::Opened& opened);
  void letGoModel();
  void seeStage(const gui_firmware::ModelView& view, bool programCloses);
  void browseForFile();

  Frame frameNow(bool dark);
  std::vector<Candidate> candidates() const;
  void drawChooseDevice(const Frame& frame);
  void drawLastResult(const Frame& frame);
  void drawChooseFile(const Frame& frame);
  void drawModelChoice(const Frame& frame);
  void drawInstall(const Frame& frame);
  void drawProgress(const Frame& frame);
  bool drawButtons(const Frame& frame);

  Parts parts_;
  gui_devices::DeviceEvents listener_;
  gui_firmware::FirmwareEventBoard board_;
  std::optional<State> state_;
  std::uint64_t opensAsked_ = 0;
};

}
