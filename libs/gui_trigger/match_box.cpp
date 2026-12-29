/*
 * SPDX-License-Identifier: MIT
 */

#include "match_box.h"

#include <algorithm>
#include <cmath>

#include "match_table.h"
#include "numbers_as_text.h"
#include "reached_text.h"

namespace bitoscope::gui_trigger {

using display_text::withThousands;

MatchBoxText matchBoxText(const MatchShown& shown, const SearchedCapture* capture,
                          const i18n::Translator& translator) {
  const auto trf = [&](const char* format, const auto&... args) { return translator.format(format, args...); };
  const auto trfn = [&](const char* one, const char* several, unsigned long n, const auto&... args) {
    return translator.formatN(one, several, n, args...);
  };
  MatchBoxText text;
  if (shown.state == MatchState::None || capture == nullptr) return text;
  const match_table::MatchTime time{capture->rateMilliHz, capture->zeroSample};
  if (shown.state == MatchState::Problem) {
    text.problem = true;
    if (shown.refusal) {
      text.title = shown.refusal->step
                       ? trf("Step {0}: {1}", *shown.refusal->step + 1, shown.refusal->text)
                       : shown.refusal->text;
    }
    return text;
  }
  if (shown.state == MatchState::Items) {
    if (shown.waits == ItemsWait::Decoders) text.title = trf("Waiting for decoders to start");
    if (shown.waits == ItemsWait::Lane) {
      text.title = trf("Waiting for lane of {0} to be decoded: {1} %", shown.decoder, shown.percent.value_or(0));
    }
    if (shown.waits == ItemsWait::Decoding) {
      text.title = trf("Decoding {0} to look for matches: {1} %", shown.decoder, shown.percent.value_or(0));
    }
  }
  if (shown.state == MatchState::Searching && shown.percent) {
    text.title = trf("Looking for matches: {} %", *shown.percent);
  }
  if (shown.state != MatchState::Ready) return text;
  const trigger_row::Matches& matches = *shown.matches;
  if (matches.found == 0) {
    text.title = trf("No match in this capture");
    text.detail = trigger_row::reachedText(matches.reached);
    if (shown.ownTriggerKeptTooLittle) {
      const match_table::MatchTime length{capture->rateMilliHz, 0};
      text.hint = trf("Capture keeps {} before its trigger, so first steps may lie before its beginning",
                                    length.shown(capture->zeroSample));
    }
    return text;
  }
  if (matches.found > matches.samples.size()) {
    text.title = trf("More than {} matches in this capture", withThousands(matches.samples.size()));
  } else {
    text.title = trfn("{} match in this capture", "{} matches in this capture",
                                    static_cast<unsigned long>(matches.found), withThousands(matches.found));
  }
  if (shown.current) {
    text.detail = trf("Match {0} at {1}", withThousands(*shown.current + 1),
                                    time.shown(matches.samples[*shown.current]));
  }
  return text;
}

std::vector<double> matchTickPixels(std::span<const uint64_t> samples, double firstVisibleSample,
                                    double samplesPerPixel, double width, double leastGap) {
  std::vector<double> ticks;
  auto at = std::ranges::lower_bound(samples, static_cast<uint64_t>((std::max)(0.0, std::ceil(firstVisibleSample))));
  while (at != samples.end()) {
    const double x = (static_cast<double>(*at) - firstVisibleSample) / samplesPerPixel;
    if (x > width) break;
    ticks.push_back(x);
    const double next = std::ceil(firstVisibleSample + (x + leastGap) * samplesPerPixel);
    at = std::lower_bound(at + 1, samples.end(), static_cast<uint64_t>((std::max)(0.0, next)));
  }
  return ticks;
}

}
