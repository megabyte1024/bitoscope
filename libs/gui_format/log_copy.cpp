/*
 * SPDX-License-Identifier: MIT
 */

#include "log_copy.h"

namespace bitoscope::gui_format {

std::string logCopyText(std::span<const LogCopyLine> lines) {
  std::string text;
  for (const LogCopyLine& line : lines) {
    text.append(line.time).append(1, '\t');
    text.append(line.level).append(1, '\t');
    text.append(line.source).append(1, '\t');
    text.append(line.message).append(1, '\n');
  }
  return text;
}

}
