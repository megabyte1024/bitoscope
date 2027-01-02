/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <vector>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel::quadrature {

constexpr uint32_t kRowSteps = 0;
constexpr uint32_t kRowEvents = 1;
constexpr uint32_t kRowErrors = 2;

constexpr uint32_t kClassForward = 0;
constexpr uint32_t kClassBackward = 1;
constexpr uint32_t kClassDirectionChange = 2;
constexpr uint32_t kClassIndex = 3;
constexpr uint32_t kClassStandsStill = 4;
constexpr uint32_t kClassSkippedState = 5;
constexpr uint32_t kClassWrongCount = 6;

std::vector<plugin::AnnotationClass> classes();

}
