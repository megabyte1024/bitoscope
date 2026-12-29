/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>

namespace bitoscope::gui_clipboard {

inline constexpr std::size_t kLongestPaste = std::size_t{1} << 20;

class SystemClipboard {
 public:
  using Answer = std::function<void(std::optional<std::string>)>;

  virtual ~SystemClipboard() = default;

  virtual void read(Answer answer) = 0;
  virtual void write(std::string text) = 0;
};

}
