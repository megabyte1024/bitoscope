/*
 * SPDX-License-Identifier: MIT
 */

#include "dshot_classes.h"

#include <array>
#include <string_view>

namespace bitoscope::decoders_lowlevel::dshot {

namespace {

using plugin::AnnotationRole;
using plugin::ValueFormat;

struct Command {
  uint32_t number;
  std::string_view name;
};

constexpr std::array<Command, 36> kCommands{{{1, "Beep 1"},
                                             {2, "Beep 2"},
                                             {3, "Beep 3"},
                                             {4, "Beep 4"},
                                             {5, "Beep 5"},
                                             {6, "ESC info request"},
                                             {7, "Spin direction 1"},
                                             {8, "Spin direction 2"},
                                             {9, "3D mode off"},
                                             {10, "3D mode on"},
                                             {11, "Settings request"},
                                             {12, "Save settings"},
                                             {13, "Extended telemetry on"},
                                             {14, "Extended telemetry off"},
                                             {20, "Spin direction normal"},
                                             {21, "Spin direction reversed"},
                                             {22, "LED 0 on"},
                                             {23, "LED 1 on"},
                                             {24, "LED 2 on"},
                                             {25, "LED 3 on"},
                                             {26, "LED 0 off"},
                                             {27, "LED 1 off"},
                                             {28, "LED 2 off"},
                                             {29, "LED 3 off"},
                                             {30, "Audio stream mode"},
                                             {31, "Silent mode"},
                                             {32, "Signal line telemetry off"},
                                             {33, "Signal line telemetry on"},
                                             {34, "Continuous eRPM telemetry"},
                                             {35, "Continuous eRPM period telemetry"},
                                             {42, "Temperature request"},
                                             {43, "Voltage request"},
                                             {44, "Current request"},
                                             {45, "Consumption request"},
                                             {46, "eRPM request"},
                                             {47, "eRPM period request"}}};

plugin::AnnotationClass classOf(uint32_t id, std::string_view name, ValueFormat format, AnnotationRole role,
                                uint32_t row, uint32_t hexDigits = 0) {
  return {.id = id,
          .name = std::string(name),
          .format = format,
          .hexDigits = hexDigits,
          .role = role,
          .rows = {row}};
}

}

uint32_t commandClass(uint32_t command) {
  if (command == 0) return kClassMotorStop;
  for (const Command& c : kCommands) {
    if (c.number == command) return kClassFirstCommand + command;
  }
  return kClassReservedCommand;
}

std::vector<plugin::AnnotationClass> classes() {
  const auto number = [](uint32_t id, std::string_view name, AnnotationRole role, uint32_t row) {
    return classOf(id, name, ValueFormat::decimal, role, row);
  };
  const auto error = [](uint32_t id, std::string_view name, ValueFormat format = ValueFormat::none,
                        uint32_t hexDigits = 0) {
    return classOf(id, name, format, AnnotationRole::error, kRowErrors, hexDigits);
  };
  constexpr auto data = AnnotationRole::data;
  std::vector<plugin::AnnotationClass> all{
      number(kClassBit, "", AnnotationRole::bit, kRowBits),
      number(kClassValue, "Value", data, kRowFields),
      number(kClassThrottleShare, "Throttle in 0.1 %", data, kRowFields),
      number(kClassTelemetry, "Telemetry request", data, kRowFields),
      classOf(kClassChecksum, "Checksum", ValueFormat::hex, data, kRowFields, 1),
      classOf(kClassMotorStop, "Motor stop", ValueFormat::none, data, kRowFrames),
      number(kClassThrottle, "Throttle", data, kRowFrames),
      number(kClassReservedCommand, "Reserved command", data, kRowFrames),
      number(kClassErpm, "eRPM", data, kRowAnswers),
      number(kClassErpmLongest, "eRPM at longest period", data, kRowAnswers),
      number(kClassTemperature, "Temperature (degrees Celsius)", data, kRowAnswers),
      number(kClassVoltage, "Voltage (mV)", data, kRowAnswers),
      number(kClassCurrent, "Current (amperes)", data, kRowAnswers),
      number(kClassDebug1, "Debug 1", data, kRowAnswers),
      number(kClassDebug2, "Debug 2", data, kRowAnswers),
      number(kClassStress, "Stress level", data, kRowAnswers),
      classOf(kClassStatus, "Status", ValueFormat::hex, data, kRowAnswers, 2),
      error(kClassWrongPulse, "Wrong pulse"),
      error(kClassShortFrame, "Bits in short frame", ValueFormat::decimal),
      error(kClassTooManyBits, "Too many bits"),
      error(kClassCutFrame, "Cut frame"),
      error(kClassWrongChecksum, "Wrong checksum, expected", ValueFormat::hex, 1),
      error(kClassRateTooLow, "Sample rate too low, kbit/s", ValueFormat::decimal),
      error(kClassWrongCode, "Wrong GCR code in answer"),
      error(kClassWrongAnswerChecksum, "Wrong checksum in answer"),
      error(kClassCutAnswer, "Cut answer"),
      error(kClassZeroPeriod, "Period of 0 in answer")};
  for (const Command& c : kCommands) {
    all.push_back(classOf(kClassFirstCommand + c.number, c.name, ValueFormat::none, data, kRowFrames));
  }
  return all;
}

}
