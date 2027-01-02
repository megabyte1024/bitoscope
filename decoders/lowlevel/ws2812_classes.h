/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <vector>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel::ws2812 {

constexpr uint32_t kRowBits = 0;
constexpr uint32_t kRowColors = 1;
constexpr uint32_t kRowFrames = 2;
constexpr uint32_t kRowErrors = 3;

constexpr uint32_t kClassBit = 0;
constexpr uint32_t kClassLeds = 1;
constexpr uint32_t kClassWrongPulse = 2;
constexpr uint32_t kClassLeftover = 3;
constexpr uint32_t kClassCut = 4;
constexpr uint32_t kClassLaterLed = 5;

constexpr uint32_t kNumberedLeds = 512;

uint32_t ledClass(uint32_t number, bool hasWhite);
std::vector<plugin::AnnotationClass> classes();

}
