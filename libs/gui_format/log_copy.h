/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <span>
#include <string>
#include <string_view>

namespace bitoscope::gui_format {

struct LogCopyLine {
  std::string_view time;
  std::string_view level;
  std::string_view source;
  std::string_view message;
};

std::string logCopyText(std::span<const LogCopyLine> lines);

}
