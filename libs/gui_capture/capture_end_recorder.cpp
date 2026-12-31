/*
 * SPDX-License-Identifier: MIT
 */

#include "capture_end_recorder.h"

#include <variant>

#include "host_la_acquisition.h"

namespace bitoscope::gui_capture {

void CaptureEndRecorder::onFacetEvent(std::string_view driverDeviceId, const bitoscope::ipc::FacetEvent& event) {
  if (event.facet != bitoscope::ipc::la::kFacetName) return;
  auto decoded = bitoscope::ipc::la::decodeEvent(event.payload);
  if (!decoded) return;
  const auto* ended = std::get_if<bitoscope::ipc::la::CaptureEnded>(&*decoded);
  if (ended == nullptr) return;
  std::lock_guard lock(mutex_);
  last_end_of_.insert_or_assign(std::string(driverDeviceId), *ended);
}

std::optional<bitoscope::ipc::la::CaptureEnded> CaptureEndRecorder::ended(std::string_view driverDeviceId,
                                                                          uint64_t captureId) const {
  std::lock_guard lock(mutex_);
  const auto last = last_end_of_.find(driverDeviceId);
  if (last == last_end_of_.end() || last->second.captureId != captureId) return std::nullopt;
  return last->second;
}

}
