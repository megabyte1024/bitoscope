/*
 * SPDX-License-Identifier: MIT
 */

#include "chosen_file.h"

#include <system_error>

namespace bitoscope::gui_file_work {

bool agreedToReplace(const ChosenFile& chosen) {
  std::error_code error;
  return chosen.dialogAskedIfThere && std::filesystem::exists(chosen.path, error);
}

}
