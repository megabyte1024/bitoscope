/*
 * SPDX-License-Identifier: MIT
 */

#include "save_command.h"

#include <system_error>
#include <utility>

#include <recent_files.h>

#include "path_text.h"
#include "typed_path.h"

namespace bitoscope::gui_session_file {

namespace {

std::filesystem::path normalised(const std::filesystem::path& path) {
  std::error_code ec;
  const std::filesystem::path absolute = std::filesystem::absolute(path, ec);
  return (ec ? path : absolute).lexically_normal();
}

}

bool saveAsksWhere(SaveCommand command, const std::optional<KnownFile>& file) {
  return command == SaveCommand::SaveAs || !file.has_value();
}

SaveDialogStart saveDialogStart(const std::optional<KnownFile>& file, const std::filesystem::path& lastFolder,
                                std::string suggestedName) {
  if (file) {
    const std::filesystem::path path = typed_text::pathOf(file->path);
    return {path.parent_path(), display_text::pathText(path.filename())};
  }
  return {lastFolder, std::move(suggestedName)};
}

void tellOfSavedFile(std::span<const gui_capture::CaptureOutcome* const> others, const gui_capture::CaptureOutcome& saved,
                     const KnownFile& file, Wrote wrote) {
  for (const gui_capture::CaptureOutcome* const other : others) {
    gui_capture::CaptureSaving& saving = *other->saving;
    if (other->saving == saved.saving || !saving.file()) continue;
    const KnownFile& known = *saving.file();
    if (!gui_prefs::sameFilePath(known.path, file.path)) continue;
    const bool sameCapture = known.deviceIndex == file.deviceIndex && other->captureId == saved.captureId &&
                             other->extent.count == saved.extent.count;
    if (sameCapture) {
      saving.fileHoldsNow(file.edits);
    } else if (wrote == Wrote::WholeFile) {
      saving.fileGone();
    }
  }
}

bool sameFile(const std::filesystem::path& a, const std::filesystem::path& b) {
  if (normalised(a) == normalised(b)) {
    return true;
  }
  std::error_code ec;
  const bool same = std::filesystem::equivalent(a, b, ec);
  return !ec && same;
}

}
