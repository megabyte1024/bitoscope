/*
 * SPDX-License-Identifier: MIT
 */

#include "unfinished_step.h"

#include <algorithm>
#include <format>
#include <vector>

#include "decoder_stack.h"

namespace bitoscope::trigger_sentence {

using namespace trigger_row;

RowSpec onlyStep(const RowSpec& row, size_t step) {
  RowSpec one;
  if (step >= row.steps.size()) return one;
  one.steps.push_back(row.steps[step]);
  const std::vector<DecoderId> used = withThoseTheyRead(row.decoders, decodersIn(row.steps[step]));
  for (size_t i = 0; i < row.decoders.size(); ++i) {
    const bool isUsed = std::ranges::contains(used, static_cast<DecoderId>(i));
    one.decoders.push_back(isUsed ? row.decoders[i] : RowDecoder{std::format("#{}", i), "unused"});
  }
  return one;
}

std::optional<std::string> unfinishedText(const RowSpec& row, size_t step) {
  RowSpec one = onlyStep(row, step);
  if (one.steps.empty()) return std::nullopt;
  for (size_t i = 0; i < row.lines.size(); ++i) one.lines.push_back({std::to_string(i), 0});
  const auto checked = check(one);
  if (checked) return std::nullopt;
  return checked.error().text;
}

}
