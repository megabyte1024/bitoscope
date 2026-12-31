/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "generator_switch_off.h"
#include "ipc_messages.h"
#include "opened_device.h"

namespace bitoscope::gui_devices {

struct DeviceEvents {
  using Opened = std::expected<bitoscope::host::OpenedDevice, bitoscope::host::OpenRefusal>;

  std::function<void(const std::filesystem::path& directory, const std::vector<std::string>& drivers)> onDriversFound;
  std::function<void(std::string_view driver, const std::expected<bitoscope::ipc::DeviceList, std::string>& list)>
      onDevicesListed;
  std::function<void(std::string_view driver, const bitoscope::ipc::DeviceInfo& device)> onDeviceAppeared;
  std::function<void(std::string_view driver, std::string_view deviceId, std::string_view reason)> onDeviceLost;
  std::function<void(std::string_view driver, std::string_view reason)> onWatchEnded;

  std::function<void(std::string_view driver, std::string_view deviceId, const Opened& opened)> onDeviceOpened;
  std::function<void(std::string_view driverDeviceId, const bitoscope::ipc::OpenProgress& progress)> onOpenProgress;
  std::function<void(std::string_view driverDeviceId, uint64_t opening, std::string_view reason)> onHostDeviceLost;
  std::function<void(std::string_view driverDeviceId, uint64_t opening, std::string_view reason)> onDriverClosed;

  std::function<void(std::string_view driverDeviceId, std::string_view facet, const std::string& reason)>
      onPropertiesRefused;
  std::function<void(std::string_view driverDeviceId, const bitoscope::gui_properties::StopOutputs& answer)>
      onOutputsStopped;
  std::function<void(std::string_view driverDeviceId, const Opened& opened)> onFirmwareDeviceOpened;
};

}
