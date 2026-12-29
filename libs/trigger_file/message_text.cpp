/*
 * SPDX-License-Identifier: MIT
 */

#include "message_text.h"

#include <cstddef>
#include <format>

namespace bitoscope::trigger_file {

std::string shownText(std::string_view text) {
  constexpr size_t kMostCharacters = 40;
  std::string shown;
  size_t characters = 0;
  for (const char c : text) {
    const auto byte = static_cast<unsigned char>(c);
    const bool begins = (byte & 0xC0) != 0x80;
    if (begins && characters == kMostCharacters) return std::format("{}...", shown);
    if (begins) ++characters;
    shown += byte < 0x20 || byte == 0x7F ? '?' : c;
  }
  return shown;
}

}
