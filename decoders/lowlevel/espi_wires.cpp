/*
 * SPDX-License-Identifier: MIT
 */

#include "espi_wires.h"

#include <array>
#include <format>
#include <string_view>

#include "native_espi.h"

namespace bitoscope::decoders_lowlevel {

namespace {

using N = NativeEspi;

constexpr uint8_t kLastIrqIndex = 1;
constexpr uint8_t kFirstSystemIndex = 2;
constexpr uint8_t kLastSystemIndex = 7;
constexpr uint32_t kWiresPerIndex = 4;
constexpr uint32_t kIrqsPerIndex = 128;

constexpr std::array<std::array<std::string_view, kWiresPerIndex>, kLastSystemIndex - kFirstSystemIndex + 1>
    kSystemWires{{
        {"SLP_S3#", "SLP_S4#", "SLP_S5#", ""},
        {"SUS_STAT#", "PLTRST#", "OOB_RST_WARN", ""},
        {"OOB_RST_ACK", "", "WAKE#", "PME#"},
        {"TARGET_BOOT_LOAD_DONE", "ERROR_FATAL", "ERROR_NONFATAL", "TARGET_BOOT_LOAD_STATUS"},
        {"SCI#", "SMI#", "RCIN#", "HOST_RST_ACK"},
        {"HOST_RST_WARN", "SMIOUT#", "NMIOUT#", ""},
    }};

EspiWire interrupt(uint8_t index, uint8_t data) {
  const uint32_t line = (data & 0x7Fu) + kIrqsPerIndex * index;
  const bool high = (data & 0x80u) != 0;
  return {high ? N::kClassIrqHigh : N::kClassIrqLow, line, std::format("IRQ {} {}", line, high ? "high" : "low")};
}

}

std::vector<EspiWire> espiWires(uint8_t index, uint8_t data) {
  if (index <= kLastIrqIndex) return {interrupt(index, data)};
  if (index > kLastSystemIndex) {
    return {{N::kClassOtherWire, uint64_t{index} << 8 | data, std::format("index 0x{:02X} = 0x{:02X}", index, data)}};
  }
  std::vector<EspiWire> wires;
  for (uint32_t bit = 0; bit < kWiresPerIndex; ++bit) {
    const std::string_view name = kSystemWires[index - kFirstSystemIndex][bit];
    const bool valid = (data >> (kWiresPerIndex + bit) & 1u) != 0;
    if (name.empty() || !valid) continue;
    const uint32_t level = data >> bit & 1u;
    wires.push_back({N::systemWireClass(index, bit), level, std::format("{}={}", name, level)});
  }
  return wires;
}

}
