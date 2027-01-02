/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <vector>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel::dshot {

constexpr uint32_t kRowBits = 0;
constexpr uint32_t kRowFields = 1;
constexpr uint32_t kRowFrames = 2;
constexpr uint32_t kRowAnswers = 3;
constexpr uint32_t kRowErrors = 4;

constexpr uint32_t kClassBit = 0;
constexpr uint32_t kClassValue = 1;
constexpr uint32_t kClassThrottleShare = 2;
constexpr uint32_t kClassTelemetry = 3;
constexpr uint32_t kClassChecksum = 4;

constexpr uint32_t kClassMotorStop = 10;
constexpr uint32_t kClassThrottle = 11;
constexpr uint32_t kClassReservedCommand = 12;
constexpr uint32_t kClassFirstCommand = 100;
constexpr uint32_t kFirstThrottleValue = 48;

constexpr uint32_t kClassErpm = 20;
constexpr uint32_t kClassErpmLongest = 21;
constexpr uint32_t kClassTemperature = 22;
constexpr uint32_t kClassVoltage = 23;
constexpr uint32_t kClassCurrent = 24;
constexpr uint32_t kClassDebug1 = 25;
constexpr uint32_t kClassDebug2 = 26;
constexpr uint32_t kClassStress = 27;
constexpr uint32_t kClassStatus = 28;

constexpr uint32_t kClassWrongPulse = 30;
constexpr uint32_t kClassShortFrame = 31;
constexpr uint32_t kClassTooManyBits = 32;
constexpr uint32_t kClassCutFrame = 33;
constexpr uint32_t kClassWrongChecksum = 34;
constexpr uint32_t kClassRateTooLow = 35;
constexpr uint32_t kClassWrongCode = 36;
constexpr uint32_t kClassWrongAnswerChecksum = 37;
constexpr uint32_t kClassCutAnswer = 38;
constexpr uint32_t kClassZeroPeriod = 39;

uint32_t commandClass(uint32_t command);
std::vector<plugin::AnnotationClass> classes();

}
