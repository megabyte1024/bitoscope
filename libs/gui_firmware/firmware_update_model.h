/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

#include "device_link.h"
#include "firmware_update_pipe_client.h"
#include "ipc_firmware_update.h"
#include "ipc_messages.h"

namespace bitoscope::gui_file_work {
class FileWorker;
}

namespace bitoscope::gui_firmware {

class FirmwareEventBoard {
 public:
  struct Latest {
    std::optional<ipc::firmware::Progress> progress;
    std::optional<ipc::firmware::Finished> finished;
    bool operator==(const Latest&) const = default;
  };

  void onFacetEvent(std::string_view driverDeviceId, const ipc::FacetEvent& event);
  Latest latest(std::string_view driverDeviceId) const;
  void clear(std::string_view driverDeviceId);

  void wake();
  void waitForNews(uint64_t& seen, std::chrono::steady_clock::time_point until);

 private:
  mutable std::mutex mutex_;
  std::condition_variable news_;
  uint64_t count_ = 0;
  std::map<std::string, Latest, std::less<>> latest_;
};

enum class Stage { Idle, Reading, Working, Ready, Refused, Running, Finished };

struct ModelView {
  Stage stage = Stage::Idle;
  std::string file;
  std::string message;
  std::optional<ipc::firmware::Verdict> verdict;
  std::string fileModel;
  bool inBootloader = false;
  std::string deviceModel;
  std::string chosenModel;
  bool confirmUnknownFile = false;
  bool confirmOtherModel = false;
  std::optional<ipc::firmware::Progress> progress;
  std::optional<ipc::firmware::Finished> finished;
  bool cancelNeedsConfirmation = false;
  bool cancelRequested = false;
};

class FirmwareUpdateModel {
 public:
  using Work = std::function<void(host::DeviceLink& link)>;
  using Failed = std::function<void(const std::string& why)>;
  struct Device {
    std::function<void(Work work, Failed failed)> ask;
    std::function<void(Work work, Failed failed)> writeFirmware;
    std::function<void()> changed;
  };
  static constexpr std::chrono::milliseconds kStatusEvery{2000};

  FirmwareUpdateModel(Device device, gui_file_work::FileWorker& files, std::string driverDeviceId,
                      ipc::firmware::FirmwareUpdateInfo info, FirmwareEventBoard& board,
                      std::chrono::milliseconds statusEvery = kStatusEvery);
  ~FirmwareUpdateModel();
  FirmwareUpdateModel(const FirmwareUpdateModel&) = delete;
  FirmwareUpdateModel& operator=(const FirmwareUpdateModel&) = delete;

  const ipc::firmware::FirmwareUpdateInfo& info() const;
  ModelView view() const;
  bool busy() const;

  void chooseFile(std::string path);
  void setChosenModel(std::string model);
  void setConfirmUnknownFile(bool confirmed);
  void setConfirmOtherModel(bool confirmed);
  void start();
  void cancel(bool confirm_cannot_capture);
  void startProgram();

 private:
  class Update;
  std::shared_ptr<Update> update_;
};

}
