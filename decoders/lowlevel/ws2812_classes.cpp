/*
 * SPDX-License-Identifier: MIT
 */

#include "ws2812_classes.h"

#include <format>

namespace bitoscope::decoders_lowlevel::ws2812 {

namespace {

using plugin::AnnotationRole;
using plugin::ValueFormat;

constexpr uint32_t kClassFirstColor = 100;
plugin::AnnotationClass classOf(uint32_t id, std::string name, ValueFormat format, AnnotationRole role, uint32_t row,
                                uint32_t hexDigits = 0) {
  return {.id = id, .name = std::move(name), .format = format, .hexDigits = hexDigits, .role = role, .rows = {row}};
}

}

uint32_t ledClass(uint32_t number, bool hasWhite) {
  return kClassFirstColor + (hasWhite ? kNumberedLeds : 0) + number;
}

std::vector<plugin::AnnotationClass> classes() {
  std::vector<plugin::AnnotationClass> all{
      classOf(kClassBit, "", ValueFormat::decimal, AnnotationRole::bit, kRowBits),
      classOf(kClassLeds, "LEDs", ValueFormat::decimal, AnnotationRole::data, kRowFrames),
      classOf(kClassWrongPulse, "Wrong pulse", ValueFormat::none, AnnotationRole::error, kRowErrors),
      classOf(kClassLeftover, "Leftover bits", ValueFormat::decimal, AnnotationRole::error, kRowErrors),
      classOf(kClassCut, "Cut frame", ValueFormat::none, AnnotationRole::error, kRowErrors),
      classOf(kClassLaterLed, "LED", ValueFormat::text, AnnotationRole::data, kRowColors)};
  for (const bool hasWhite : {false, true}) {
    for (uint32_t n = 1; n <= kNumberedLeds; ++n) {
      all.push_back(classOf(ledClass(n, hasWhite), std::format("LED {}", n), ValueFormat::hex, AnnotationRole::data,
                            kRowColors, hasWhite ? 8 : 6));
    }
  }
  return all;
}

}
