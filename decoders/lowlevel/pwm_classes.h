/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <vector>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel::pwm {

constexpr uint32_t kRowSignal = 0;
constexpr uint32_t kRowEvents = 1;
constexpr uint32_t kRowErrors = 2;

constexpr uint32_t kClassSignal = 0;
constexpr uint32_t kClassStaysHigh = 1;
constexpr uint32_t kClassStaysLow = 2;
constexpr uint32_t kClassStartsAgain = 3;
constexpr uint32_t kClassFewSamples = 4;
constexpr uint32_t kClassPulseShort = 5;
constexpr uint32_t kClassPulseLong = 6;
constexpr uint32_t kClassDutyLow = 7;
constexpr uint32_t kClassDutyHigh = 8;

std::vector<plugin::AnnotationClass> classes();

}
