/*
 * SPDX-License-Identifier: MIT
 */

#include "unsaved_captures.h"

#include <algorithm>

namespace bitoscope::gui_capture {

namespace {

struct Unsaved {
  std::optional<uint64_t> number;
  const CaptureSaving* saving = nullptr;
};

std::vector<Unsaved> unsavedOf(const CaptureHistory& list, const PanelCapture& onScreen) {
  std::vector<Unsaved> unsaved;
  const auto add = [&unsaved](std::optional<uint64_t> number, const CaptureOutcome& capture) {
    if (capture.saving->unsaved()) unsaved.push_back({number, capture.saving.get()});
  };
  bool listed = false;
  for (const HistoryEntry& entry : list.entries()) {
    if (!entry.capture) continue;
    const bool shown = onScreen.kept() && list.shown() == entry.number;
    listed = listed || shown;
    add(entry.number, shown ? *onScreen.kept() : *entry.capture);
  }
  if (onScreen.kept() && !listed) add(std::nullopt, *onScreen.kept());
  return unsaved;
}

}

std::vector<UnsavedCapture> unsavedCaptures(const CaptureHistory& list, const PanelCapture& onScreen) {
  std::vector<UnsavedCapture> unsaved;
  for (const Unsaved& one : unsavedOf(list, onScreen)) unsaved.push_back({one.number, one.saving->file().has_value()});
  return unsaved;
}

std::optional<std::string> lastSaveError(const CaptureHistory& list, const PanelCapture& onScreen) {
  for (const Unsaved& one : unsavedOf(list, onScreen)) {
    if (one.saving->lastError()) return one.saving->lastError();
  }
  return std::nullopt;
}

std::optional<NextSave> nextToSave(const CaptureHistory& list, const PanelCapture& onScreen, bool nameIsChosen) {
  const std::vector<UnsavedCapture> unsaved = unsavedCaptures(list, onScreen);
  if (unsaved.empty()) return std::nullopt;
  if (const auto known = std::ranges::find(unsaved, true, &UnsavedCapture::hasFile); known != unsaved.end()) {
    return NextSave{*known, FileOfSave::Known};
  }
  const bool alone = unsaved.size() == 1 && !nameIsChosen;
  return NextSave{unsaved.front(), alone ? FileOfSave::ToBeAsked : FileOfSave::Numbered};
}

}
