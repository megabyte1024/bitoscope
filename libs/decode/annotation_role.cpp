/*
 * SPDX-License-Identifier: MIT
 */

#include "annotation_role.h"

#include <array>
#include <cstddef>

namespace bitoscope::decode {

namespace {

constexpr std::array<std::string_view, 10> kNames{"none",  "data",    "start",   "stop", "ok",
                                                  "error", "control", "address", "bit",  "info"};

}

std::string_view annotationRoleName(AnnotationRole role) {
  const auto index = static_cast<std::size_t>(role);
  return index < kNames.size() ? kNames[index] : kNames[0];
}

}
