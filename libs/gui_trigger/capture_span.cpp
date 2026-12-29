/*
 * SPDX-License-Identifier: MIT
 */

#include "capture_span.h"

#include <algorithm>

#include "duration_text.h"
#include "mul_div.h"

namespace bitoscope::gui_trigger {

using trigger_file::kTimeUnits;
using trigger_row::Duration;
using trigger_row::kPicosecondsPerSecondTimesMilli;

namespace {

constexpr uint64_t kLongest = INT64_MAX;
constexpr uint64_t kFinestShown = 1'000;

Duration timeOf(uint64_t samples, uint64_t rateMilliHz) {
  if (samples >= fixed_math::mulDivFloor(kLongest, rateMilliHz, kPicosecondsPerSecondTimesMilli)) return {kLongest};
  return {fixed_math::mulDivRound(samples, kPicosecondsPerSecondTimesMilli, rateMilliHz)};
}

std::string roundedText(Duration time) {
  uint64_t step = 1;
  for (const auto& unit : kTimeUnits) {
    if (unit.name == "min") break;
    if (time.picoseconds >= unit.picoseconds) step = (std::max)(unit.picoseconds / kFinestShown, uint64_t{1});
  }
  const uint64_t rest = time.picoseconds % step;
  return trigger_file::durationText({time.picoseconds - rest + (rest >= step - rest ? step : 0)});
}

}

std::string spanText(uint64_t samples, uint64_t rateMilliHz) { return roundedText(timeOf(samples, rateMilliHz)); }

std::string beforeAndAfter(uint64_t samplesBefore, uint64_t samplesAfter, uint64_t rateMilliHz,
                           const i18n::Translator& translator) {
  if (rateMilliHz == 0) return {};
  const auto trf = [&](const char* format, const auto&... args) { return translator.format(format, args...); };
  const std::string before = spanText(samplesBefore, rateMilliHz);
  const std::string after = spanText(samplesAfter, rateMilliHz);
  if (samplesBefore == 0) return trf("Nothing before, {0} after", after);
  if (samplesAfter == 0) return trf("{0} before, nothing after", before);
  return trf("{0} before, {1} after", before, after);
}

}
