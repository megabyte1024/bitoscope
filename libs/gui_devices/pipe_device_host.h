/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

#include "device_host.h"
#include "pipe_driver_host.h"

namespace bitoscope::gui_devices {

class PipeDeviceHost final : public DeviceHost {
 public:
  explicit PipeDeviceHost(bitoscope::host::PipeDriverHostOptions options);
  ~PipeDeviceHost() override;
  PipeDeviceHost(const PipeDeviceHost&) = delete;
  PipeDeviceHost& operator=(const PipeDeviceHost&) = delete;

  std::filesystem::path driverDirectory() const override;
  std::vector<std::string> drivers() override;
  std::expected<bitoscope::ipc::DeviceList, std::string> listDevices(std::string_view driver) override;
  std::expected<void, std::string> watch(std::string_view driver,
                                         bitoscope::host::DeviceWatcherEvents events) override;
  std::expected<std::shared_ptr<bitoscope::host::DeviceLink>, bitoscope::host::OpenRefusal> open(
      std::string_view driver, std::string_view deviceId, std::uint64_t opening, std::stop_token endWait) override;
  std::expected<void, std::string> listAgain(std::string_view driver) override;
  void endLooking() override;
  void stopWatching() override;

 private:
  std::shared_ptr<bitoscope::host::DeviceWatcher> watcherOf(std::string_view driver);

  std::filesystem::path directory_;
  std::function<void(std::string_view)> onEndedByHost_;
  std::stop_source lookingEnds_;
  bitoscope::host::PipeDriverHost host_;
  std::mutex mutex_;
  std::vector<std::pair<std::string, std::shared_ptr<bitoscope::host::DeviceWatcher>>> watchers_;
};

}
