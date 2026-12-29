/*
 * SPDX-License-Identifier: MIT
 */

#include "device_abilities.h"

#include "capture_settings.h"

namespace bitoscope::gui_capture {

std::optional<DeviceAbilities::Abilities> DeviceAbilities::readAnew(std::string_view driverDeviceId,
                                                                    const bitoscope::host::OpenedDevice& device) {
  const bool sameDevice = driverDeviceId == driverDeviceId_;
  if (sameDevice && device.opening == opening_) return std::nullopt;
  opening_ = device.opening;
  if (sameDevice && device.device.facets == facets_) return std::nullopt;
  driverDeviceId_ = driverDeviceId;
  facets_ = device.device.facets;
  return capabilitiesOf(device.device);
}

}
