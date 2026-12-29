/*
 * SPDX-License-Identifier: MIT
 */

#include "dialog_folder.h"

namespace bitoscope::gui_file_work {

std::optional<std::filesystem::path> dialogFolder(const std::optional<std::filesystem::path>& answered,
                                                  std::chrono::milliseconds waited) {
  if (!answered && waited >= kLongestWaitForFolder) return std::filesystem::path();
  return answered;
}

}
