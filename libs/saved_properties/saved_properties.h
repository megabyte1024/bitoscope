/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <span>
#include <vector>

#include "capture_writer.h"
#include "ipc_messages.h"
#include "ipc_properties.h"

namespace bitoscope::saved_properties {

std::vector<capture::SavedProperty> savedDeviceProperties(std::span<const ipc::props::PropertyValue> sent,
                                                          const ipc::DeviceInfo& device);

}
