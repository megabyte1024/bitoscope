/*
 * SPDX-License-Identifier: MIT
 */

#include "program_words.h"

#include <format>
#include <vector>

namespace bitoscope::capture {

std::string useOneOrFreeMemory(std::initializer_list<std::string_view> means) {
  std::vector<std::string_view> had;
  for (const std::string_view one : means) {
    if (!one.empty()) had.push_back(one);
  }
  if (had.empty()) return "free memory";
  std::string advice = "use ";
  for (size_t i = 0; i < had.size(); ++i) {
    if (i != 0) advice += i + 1 == had.size() ? " or " : ", ";
    advice += had[i];
  }
  return std::format("{}, or free memory", advice);
}

}
