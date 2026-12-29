/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ipc_messages.h"
#include "la_pipe_client.h"
#include "opened_device.h"

namespace bitoscope::gui_capture {

class DeviceAbilities {
 public:
  using Abilities = std::expected<bitoscope::host::pipe::LaCapabilities, std::string>;

  std::optional<Abilities> readAnew(std::string_view driverDeviceId, const bitoscope::host::OpenedDevice& device);
  const std::string& driverDeviceId() const { return driverDeviceId_; }

 private:
  std::string driverDeviceId_;
  uint64_t opening_ = 0;
  std::vector<bitoscope::ipc::FacetInfo> facets_;
};

}
