/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

#include "ipc_la_acquisition.h"
#include "ipc_messages.h"

namespace bitoscope::gui_capture {

class CaptureEndRecorder {
 public:
  void onFacetEvent(std::string_view driverDeviceId, const bitoscope::ipc::FacetEvent& event);
  std::optional<bitoscope::ipc::la::CaptureEnded> ended(std::string_view driverDeviceId, uint64_t captureId) const;

 private:
  mutable std::mutex mutex_;
  std::map<std::string, bitoscope::ipc::la::CaptureEnded, std::less<>> last_end_of_;
};

}
