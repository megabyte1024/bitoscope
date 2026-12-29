/*
 * SPDX-License-Identifier: MIT
 */

#include "trigger_use.h"

#include <algorithm>
#include <format>

#include "decoder_stack.h"
#include "step_access.h"

namespace bitoscope::gui_trigger {

using namespace trigger_row;

namespace {

void addStepOnce(StepNumbers& steps, size_t step) {
  if (steps.empty() || steps.back() != step) steps.push_back(step);
}

}

TriggerUse triggerUse(const RowSpec& row, std::span<const SessionDecoder> session) {
  TriggerUse use;
  RowSpec read = row;
  std::vector<StackSettings> lanes;
  if (!row.decoders.empty()) {
    const RowSpec shown = rowOfSession(session);
    for (DecoderId lane = 0; lane < session.size(); ++lane) lanes.push_back(settingsOf(shown, lane));
  }
  for (size_t number = 0; number < read.steps.size(); ++number) {
    const auto takeLine = [&](const LineId& line) {
      if (line < row.lines.size()) addStepOnce(use.stepsOfChannel[row.lines[line].deviceChannel], number);
    };
    forEachLine(read.steps[number], takeLine);
    for (const DecoderId id : withThoseTheyRead(row.decoders, decodersIn(row.steps[number]))) {
      for (const DecoderLine& used : row.decoders[id].lines) takeLine(used.line);
      const StackSettings settings = settingsOf(row, id);
      for (size_t lane = 0; lane < lanes.size(); ++lane) {
        if (settings == lanes[lane]) addStepOnce(use.stepsOfDecoder[session[lane].id], number);
      }
    }
  }
  return use;
}

std::string stepsText(const StepNumbers& steps, const i18n::Translator& translator) {
  std::string numbers;
  for (const size_t step : steps) numbers += std::format("{}{}", numbers.empty() ? "" : ", ", step + 1);
  const auto trf = [&](const char* format, const auto&... args) { return translator.format(format, args...); };
  return steps.size() == 1 ? trf("Step {0}", numbers) : trf("Steps {0}", numbers);
}

std::string nameOrSentence(const std::string& name, std::span<const std::string> sentence) {
  std::string text = name;
  if (name.empty()) {
    for (const std::string& line : sentence) text += std::format("{}{}", text.empty() ? "" : " ", line);
  }
  constexpr char kFirstPrintable = ' ';
  std::ranges::replace_if(text, [](char c) { return static_cast<unsigned char>(c) < kFirstPrintable; }, ' ');
  return text;
}

}
