/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <optional>

namespace bitoscope::gui_capture {

class SaveAll {
 public:
  enum class Step { SaveNext, Wait, Done, Failed };

  Step next(std::size_t unsaved, bool saving);

 private:
  std::optional<std::size_t> unsavedBefore_;
};

}
