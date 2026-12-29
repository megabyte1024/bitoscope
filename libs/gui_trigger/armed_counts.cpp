/*
 * SPDX-License-Identifier: MIT
 */

#include "armed_counts.h"

#include <algorithm>

#include "numbers_as_text.h"

namespace bitoscope::gui_trigger {

namespace {

bool sameTrigger(const trigger_row::RowSpec& one, const trigger_row::RowSpec& other) {
  const auto sameSettings = [](const trigger_row::RowDecoder& a, const trigger_row::RowDecoder& b) {
    return a.decoder == b.decoder && a.lines == b.lines && a.options == b.options && a.reads == b.reads;
  };
  return one.steps == other.steps && std::ranges::equal(one.decoders, other.decoders, sameSettings) &&
         std::ranges::equal(one.lines, other.lines, {}, &trigger_row::Line::deviceChannel,
                            &trigger_row::Line::deviceChannel);
}

std::string countText(uint64_t count, const i18n::Translator& translator) {
  const auto tr = [&](const char* text) { return translator.tr(text); };
  const auto trfn = [&](const char* one, const char* many, unsigned long n, const auto&... args) {
    return translator.formatN(one, many, n, args...);
  };
  if (count == 0) return tr("never seen");
  if (count == 1) return tr("seen once");
  const std::string number = display_text::withThousands(count);
  return trfn("seen {0} time", "seen {0} times", static_cast<unsigned long>(count), number);
}

}

void ArmedCounts::start(const trigger_row::RowSpec& row) {
  row_ = row;
  counts_ = {};
}

void ArmedCounts::counted(const trigger_row::StepCounts& counts) { counts_ = counts; }

void ArmedCounts::keepFor(const trigger_row::RowSpec& row) {
  if (row_ && !sameTrigger(*row_, row)) row_.reset();
}

bool ArmedCounts::shown() const { return row_ && counts_.steps >= 2 && counts_.steps == row_->steps.size(); }

std::vector<std::string> ArmedCounts::cardTexts(const i18n::Translator& translator) const {
  std::vector<std::string> texts;
  if (!shown()) return texts;
  for (const uint64_t count : counts_.view()) texts.push_back(countText(count, translator));
  return texts;
}

std::optional<size_t> ArmedCounts::waitsAt() const {
  if (!shown()) return std::nullopt;
  const auto never = std::ranges::find(counts_.view(), uint64_t{0});
  return (std::min)(static_cast<size_t>(never - counts_.view().begin()), size_t{counts_.steps} - 1);
}

std::string ArmedCounts::statusLine(const i18n::Translator& translator) const {
  const auto trf = [&](const char* format, const auto&... args) { return translator.format(format, args...); };
  std::string line;
  const std::vector<std::string> texts = cardTexts(translator);
  for (size_t i = 0; i < texts.size(); ++i) {
    if (i != 0) line += ", ";
    line += trf("step {0} {1}", i + 1, texts[i]);
  }
  return line;
}

}
