/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>

#include <capture_outcome.h>
#include <capture_saving.h>

namespace bitoscope::gui_session_file {

enum class SaveCommand {
  Save,
  SaveAs,
};

using gui_capture::KnownFile;

bool saveAsksWhere(SaveCommand command, const std::optional<KnownFile>& file);

struct SaveDialogStart {
  std::filesystem::path folder;
  std::string fileName;
  bool operator==(const SaveDialogStart&) const = default;
};
SaveDialogStart saveDialogStart(const std::optional<KnownFile>& file, const std::filesystem::path& lastFolder,
                                std::string suggestedName);

bool sameFile(const std::filesystem::path& a, const std::filesystem::path& b);

enum class Wrote { WholeFile, OnlyEdits };

void tellOfSavedFile(std::span<const gui_capture::CaptureOutcome* const> others, const gui_capture::CaptureOutcome& saved,
                     const KnownFile& file, Wrote wrote);

}
