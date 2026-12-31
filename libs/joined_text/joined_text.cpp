/*
 * SPDX-License-Identifier: MIT
 */

#include "joined_text.h"

namespace bitoscope::joined_text {

std::string joined(std::span<const std::string> parts, std::string_view between) {
  std::string text;
  for (const std::string& part : parts) {
    if (&part != &parts.front()) text += between;
    text += part;
  }
  return text;
}

}
