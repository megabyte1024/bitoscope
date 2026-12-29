/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "capture_history.h"
#include "panel_capture.h"

namespace bitoscope::gui_capture {

struct UnsavedCapture {
  std::optional<uint64_t> number;
  bool hasFile = false;
  bool operator==(const UnsavedCapture&) const = default;
};

std::vector<UnsavedCapture> unsavedCaptures(const CaptureHistory& list, const PanelCapture& onScreen);

std::optional<std::string> lastSaveError(const CaptureHistory& list, const PanelCapture& onScreen);

enum class FileOfSave { Known, ToBeAsked, Numbered };

struct NextSave {
  UnsavedCapture capture;
  FileOfSave file = FileOfSave::Known;
  bool operator==(const NextSave&) const = default;
};

std::optional<NextSave> nextToSave(const CaptureHistory& list, const PanelCapture& onScreen, bool nameIsChosen);

}
