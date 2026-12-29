/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <filesystem>

namespace bitoscope::gui_file_work {

struct ChosenFile {
  std::filesystem::path path;
  bool dialogAskedIfThere = false;
};

bool agreedToReplace(const ChosenFile& chosen);

}
