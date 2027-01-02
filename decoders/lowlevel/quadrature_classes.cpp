/*
 * SPDX-License-Identifier: MIT
 */

#include "quadrature_classes.h"

#include <array>
#include <string>
#include <string_view>

namespace bitoscope::decoders_lowlevel::quadrature {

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

constexpr std::array<Kind, 7> kKinds{{
    {kClassForward, "Forward", ValueFormat::text, AnnotationRole::data, kRowSteps},
    {kClassBackward, "Backward", ValueFormat::text, AnnotationRole::data, kRowSteps},
    {kClassDirectionChange, "Direction change", ValueFormat::text, AnnotationRole::info, kRowEvents},
    {kClassIndex, "Index pulse", ValueFormat::text, AnnotationRole::info, kRowEvents},
    {kClassStandsStill, "Stands still", ValueFormat::text, AnnotationRole::info, kRowEvents},
    {kClassSkippedState, "Skipped state", ValueFormat::none, AnnotationRole::error, kRowErrors},
    {kClassWrongCount, "Wrong count between index pulses", ValueFormat::text, AnnotationRole::error, kRowErrors},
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
