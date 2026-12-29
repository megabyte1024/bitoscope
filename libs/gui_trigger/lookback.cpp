/*
 * SPDX-License-Identifier: MIT
 */

#include "lookback.h"

#include <algorithm>
#include <variant>

#include "capture_span.h"
#include "duration_text.h"
#include "each_kind.h"
#include "trigger_split.h"

namespace bitoscope::gui_trigger {

using namespace trigger_row;

namespace {

constexpr uint64_t kLongest = INT64_MAX;

Duration widest(const Width& width) {
  return width.rule == WidthRule::Between || width.rule == WidthRule::Outside ? width.high : width.low;
}

std::optional<Duration> measuringTime(const PlainStep& step) {
  using Answer = std::optional<Duration>;
  return std::visit(
      Overloaded{[](const OneOf<QuietStep, WaitStep> auto& lasting) -> Answer { return lasting.time; },
                 [](const OneOf<PulseStep, IntervalStep> auto& measured) -> Answer { return widest(measured.width); },
                 [](const PatternStep& pattern) -> Answer {
                   if (pattern.rule == PatternRule::Lasts) return pattern.time;
                   if (pattern.rule == PatternRule::Lasted) return widest(pattern.width);
                   return std::nullopt;
                 },
                 [](const OneOf<EdgeStep, EdgeCountStep, SetupHoldStep, DecodedStep> auto&) -> Answer {
                   return std::nullopt;
                 }},
      step);
}

std::optional<Duration> measuringTime(const Step& step) {
  if (const auto* plain = std::get_if<PlainStep>(&step.kind)) return measuringTime(*plain);
  Duration longest;
  for (const PlainStep& part : std::get<AnyOfStep>(step.kind).parts) {
    const auto time = measuringTime(part);
    if (!time) return std::nullopt;
    longest = (std::max)(longest, *time);
  }
  return longest;
}

struct Lookback {
  Duration known;
  bool unknownPart = false;
};

Lookback lookbackOf(const RowSpec& row) {
  Lookback back;
  for (size_t i = 0; i < row.steps.size(); ++i) {
    const Step& step = row.steps[i];
    std::optional<Duration> time = i == 0 ? std::nullopt : step.atMost;
    if (!time) time = measuringTime(step);
    if (!time) {
      back.unknownPart = back.unknownPart || i != 0;
      continue;
    }
    if (i != 0 && step.atLeast) time = (std::max)(*time, *step.atLeast);
    back.known.picoseconds += (std::min)(time->picoseconds, kLongest - back.known.picoseconds);
  }
  return back;
}

uint32_t percentHolding(uint64_t lengthSamples, uint64_t samples) {
  uint32_t percent = 0;
  while (percent < 100 && trigger::preTriggerSamplesForRatio(lengthSamples, percent) < samples) ++percent;
  return percent;
}

}

std::optional<KeepNote> keepNote(const RowSpec& row, uint64_t lengthSamples, uint64_t samplesBefore,
                                 uint64_t rateMilliHz, const i18n::Translator& translator) {
  if (rateMilliHz == 0 || lengthSamples == 0) return std::nullopt;
  const auto tr = [&](const char* text) { return translator.tr(text); };
  const auto trf = [&](const char* format, const auto&... args) { return translator.format(format, args...); };
  const Lookback back = lookbackOf(row);
  const uint64_t needed = samplesAtLeast(back.known, rateMilliHz);
  if (needed <= samplesBefore) {
    if (!back.unknownPart || samplesBefore != 0) return std::nullopt;
    return KeepNote{tr("First steps may lie before beginning of capture: keep some time before trigger"),
                    std::nullopt,
                    {}};
  }
  const std::string time = trigger_file::durationText(back.known);
  KeepNote note;
  if (samplesBefore == 0) {
    note.text = trf("Trigger looks back up to {0}, but nothing is kept before it", time);
  } else {
    const std::string kept = spanText(samplesBefore, rateMilliHz);
    note.text = trf("Trigger looks back up to {0}, but only {1} are kept before it", time, kept);
  }
  if (needed >= lengthSamples) {
    const std::string length = spanText(lengthSamples, rateMilliHz);
    note.text = trf("{0}, and length is only {1}", note.text, length);
    return note;
  }
  note.percent = percentHolding(lengthSamples, needed);
  note.button = trf("Keep {0} before trigger", time);
  return note;
}

}
