/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "translator.h"
#include "match_search.h"

namespace bitoscope::gui_trigger {

struct MatchBoxText {
  std::string title;
  std::string detail;
  std::string hint;
  bool problem = false;

  bool operator==(const MatchBoxText&) const = default;
};

MatchBoxText matchBoxText(const MatchShown& shown, const SearchedCapture* capture, const i18n::Translator& translator);

std::vector<double> matchTickPixels(std::span<const uint64_t> samples, double firstVisibleSample,
                                    double samplesPerPixel, double width, double leastGap);

}
