/*
 * SPDX-License-Identifier: MIT
 */

#include "pwm_classes.h"

#include <array>
#include <string_view>

namespace bitoscope::decoders_lowlevel::pwm {

namespace {

using plugin::AnnotationRole;
using plugin::ValueFormat;

struct Kind {
  uint32_t id;
  std::string_view name;
  ValueFormat format;
  AnnotationRole role;
  uint32_t row;
};

constexpr std::array<Kind, 9> kKinds{{
    {kClassSignal, "Duty cycle", ValueFormat::text, AnnotationRole::data, kRowSignal},
    {kClassStaysHigh, "Stays high", ValueFormat::none, AnnotationRole::info, kRowEvents},
    {kClassStaysLow, "Stays low", ValueFormat::none, AnnotationRole::info, kRowEvents},
    {kClassStartsAgain, "Starts again", ValueFormat::none, AnnotationRole::info, kRowEvents},
    {kClassFewSamples, "Too few samples in period", ValueFormat::text, AnnotationRole::error, kRowErrors},
    {kClassPulseShort, "Pulse too short", ValueFormat::text, AnnotationRole::error, kRowErrors},
    {kClassPulseLong, "Pulse too long", ValueFormat::text, AnnotationRole::error, kRowErrors},
    {kClassDutyLow, "Duty cycle too low", ValueFormat::text, AnnotationRole::error, kRowErrors},
    {kClassDutyHigh, "Duty cycle too high", ValueFormat::text, AnnotationRole::error, kRowErrors},
}};

}

std::vector<plugin::AnnotationClass> classes() {
  std::vector<plugin::AnnotationClass> all;
  for (const Kind& k : kKinds) {
    all.push_back({.id = k.id, .name = std::string(k.name), .format = k.format, .role = k.role, .rows = {k.row}});
  }
  return all;
}

}
