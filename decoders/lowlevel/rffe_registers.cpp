/*
 * SPDX-License-Identifier: MIT
 */

#include "rffe_registers.h"

#include <array>
#include <format>
#include <iterator>
#include <utility>

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint32_t kPmTrig = 0x1C;
constexpr uint32_t kManufacturerAndUsid = 0x1F;

constexpr std::array<std::pair<uint32_t, std::string_view>, 14> kNames{{
    {0x1A, "RFFE_STATUS"},
    {0x1B, "GROUP_SID"},
    {kPmTrig, "PM_TRIG"},
    {0x1D, "PRODUCT_ID"},
    {0x1E, "MANUFACTURER_ID"},
    {kManufacturerAndUsid, "MAN_USID"},
    {0x20, "EXT_PRODUCT_ID"},
    {0x21, "REV_ID"},
    {0x22, "GSID"},
    {0x23, "UDR_RST"},
    {0x24, "ERR_SUM"},
    {0x2B, "BUS_LD"},
    {0x2D, "EXT_TRIG_MASK"},
    {0x2E, "EXT_TRIG"},
}};

constexpr uint32_t kPowerModeShift = 6;
constexpr std::array<std::string_view, 4> kPowerModes{"active", "startup", "low power", "reserved"};
constexpr uint32_t kMaskShift = 3;
constexpr uint32_t kTriggers = 3;
constexpr uint32_t kTriggerBits = (1u << kTriggers) - 1;

void listSet(std::string& text, std::string_view what, uint32_t bits) {
  if (bits == 0) return;
  std::format_to(std::back_inserter(text), ", {}", what);
  for (uint32_t i = 0; i < kTriggers; ++i) {
    if ((bits >> i & 1u) != 0) std::format_to(std::back_inserter(text), " {}", i);
  }
}

}

std::string_view rffeRegisterName(uint32_t address) {
  for (const auto& [known, name] : kNames) {
    if (known == address) return name;
  }
  return {};
}

std::string rffeRegisterWords(uint32_t address, uint8_t value) {
  if (address == kManufacturerAndUsid) return std::format("USID 0x{:X}", value & 0xF);
  if (address != kPmTrig) return {};
  std::string text(kPowerModes[value >> kPowerModeShift]);
  listSet(text, "mask", (value >> kMaskShift) & kTriggerBits);
  listSet(text, "trigger", value & kTriggerBits);
  return text;
}

}
