/*
 * SPDX-License-Identifier: MIT
 */

#include "espi_packets.h"

#include <array>
#include <format>
#include <iterator>
#include <string_view>

#include "native_espi.h"

namespace bitoscope::decoders_lowlevel {

namespace {

using N = NativeEspi;

constexpr uint32_t kLongestLength = 4'096;
constexpr uint8_t kLatencyMessage = 0x01;

constexpr std::array<std::string_view, 15> kCycleNames{"Memory read 32",
                                                       "Memory read 64",
                                                       "Memory write 32",
                                                       "Memory write 64",
                                                       "Message",
                                                       "Message with data",
                                                       "Completion",
                                                       "Completion with data",
                                                       "Unsuccessful completion",
                                                       "OOB message",
                                                       "Flash read",
                                                       "Flash write",
                                                       "Flash erase",
                                                       "RPMC OP1",
                                                       "RPMC OP2"};

std::optional<uint32_t> memoryClass(uint8_t type, bool writes) {
  if (type > 3 || ((type & 1u) != 0) != writes) return std::nullopt;
  constexpr std::array<uint32_t, 4> kClasses{N::kClassMemoryRead32, N::kClassMemoryWrite32, N::kClassMemoryRead64,
                                             N::kClassMemoryWrite64};
  return kClasses[type];
}

std::optional<uint32_t> completionClass(uint8_t type) {
  if (type == 0x06) return N::kClassCompletion;
  if ((type & 0xF9) == 0x09) return N::kClassCompletionData;
  if ((type & 0xF9) == 0x08) return N::kClassCompletionFailed;
  return std::nullopt;
}

std::optional<uint32_t> postedClass(uint8_t type) {
  if ((type & 0xF0) == 0x10) return (type & 1u) != 0 ? N::kClassMessageData : N::kClassMessage;
  if (const auto write = memoryClass(type, true)) return write;
  return completionClass(type);
}

std::optional<uint32_t> flashClass(uint8_t type) {
  constexpr std::array<uint32_t, 3> kPlain{N::kClassFlashRead, N::kClassFlashWrite, N::kClassFlashErase};
  if (type < kPlain.size()) return kPlain[type];
  if ((type & 0x9F) == 0x03) return N::kClassRpmcFirst;
  if ((type & 0x9F) == 0x04) return N::kClassRpmcSecond;
  return std::nullopt;
}

std::string grouped(uint64_t n) {
  std::string text = std::to_string(n);
  for (size_t at = text.size(); at > 3; at -= 3) text.insert(at - 3, 1, '\'');
  return text;
}

std::string sizeText(uint32_t length) {
  const uint32_t bytes = length == 0 ? kLongestLength : length;
  return std::format("{} byte{}", grouped(bytes), bytes == 1 ? "" : "s");
}

std::string eraseText(uint32_t code, bool targetFlash) {
  constexpr std::array<std::string_view, 6> kController{"", "4 KB", "64 KB", "", "128 KB", "256 KB"};
  constexpr std::array<std::string_view, 6> kTarget{"4 KB", "32 KB", "64 KB", "128 KB", "", ""};
  const auto& sizes = targetFlash ? kTarget : kController;
  if (code < sizes.size() && !sizes[code].empty()) return std::string(sizes[code]);
  return std::format("size code 0x{:X}", code);
}

std::string latencyText(uint32_t specific) {
  constexpr std::array<uint64_t, 6> kScaleNanoseconds{1, 32, 1'024, 32'768, 1'048'576, 33'554'432};
  const uint32_t first = specific >> 24;
  const uint32_t scale = first >> 2 & 7u;
  if ((first & 0x80u) == 0) return "no latency requirement";
  if (scale >= kScaleNanoseconds.size()) return "latency with reserved scale";
  const uint64_t value = specific >> 16 & 0x3FFu;
  return std::format("latency {} ns", grouped(value * kScaleNanoseconds[scale]));
}

void appendData(const std::vector<uint8_t>& data, std::vector<std::string>& parts) {
  parts.back() += " = " + espiHexBytes(data);
}

void smbusParts(const std::vector<uint8_t>& d, std::vector<std::string>& parts) {
  constexpr size_t kHeader = 3;
  const bool block = d.size() >= kHeader && (d[0] & 1u) == 0 &&
                     (d.size() == d[2] + kHeader || d.size() == d[2] + kHeader + 1);
  if (!block) return appendData(d, parts);
  parts.push_back(std::format("SMBus 0x{:02X}", d[0] >> 1));
  parts.push_back(std::format("command 0x{:02X}", d[1]));
  const auto payload = std::span(d).subspan(kHeader, d[2]);
  if (!payload.empty()) parts.back() += " = " + espiHexBytes(payload);
  if (d.size() > d[2] + kHeader) parts.push_back(std::format("PEC {:02X}", d.back()));
}

}

std::string espiHexBytes(std::span<const uint8_t> bytes) {
  std::string text;
  for (const uint8_t byte : bytes) std::format_to(std::back_inserter(text), "{}{:02X}", text.empty() ? "" : " ", byte);
  return text;
}

std::optional<uint32_t> espiCycleClass(EspiContent content, uint8_t type) {
  switch (content) {
    case EspiContent::posted: return postedClass(type);
    case EspiContent::nonPosted: return memoryClass(type, false);
    case EspiContent::completion: return completionClass(type);
    case EspiContent::oob: return type == 0x21 ? std::optional<uint32_t>(N::kClassOobMessage) : std::nullopt;
    case EspiContent::flash: return flashClass(type);
    default: return std::nullopt;
  }
}

std::vector<EspiStep> espiStepsAfterLength(const EspiPacket& packet) {
  std::vector<EspiStep> steps;
  bool data = false;
  switch (packet.cls) {
    case N::kClassMemoryWrite32: data = true; [[fallthrough]];
    case N::kClassMemoryRead32: steps.push_back({EspiField::packetAddress32, 4}); break;
    case N::kClassMemoryWrite64: data = true; [[fallthrough]];
    case N::kClassMemoryRead64: steps.push_back({EspiField::packetAddress64, 8}); break;
    case N::kClassFlashWrite: data = true; [[fallthrough]];
    case N::kClassFlashRead:
    case N::kClassFlashErase: steps.push_back({EspiField::packetAddress32, 4}); break;
    case N::kClassMessageData: data = true; [[fallthrough]];
    case N::kClassMessage:
      steps.push_back({EspiField::messageCode, 1});
      steps.push_back({EspiField::messageBytes, 4});
      break;
    case N::kClassCompletionData:
    case N::kClassRpmcFirst:
    case N::kClassOobMessage: data = true; break;
    default: break;
  }
  const uint32_t bytes = packet.length == 0 ? kLongestLength : packet.length;
  if (data) steps.insert(steps.end(), bytes, {EspiField::packetData, 1});
  return steps;
}

void espiPacketParts(const EspiPacket& packet, bool targetFlash, std::vector<std::string>& parts) {
  parts.emplace_back(kCycleNames[packet.cls - N::kClassMemoryRead32]);
  if (packet.cls == N::kClassCompletionData || packet.cls == N::kClassCompletionFailed) {
    constexpr std::array<std::string_view, 4> kPlaces{"middle part", "first part", "last part", ""};
    const std::string_view place = kPlaces[packet.type >> 1 & 3u];
    if (!place.empty()) parts.emplace_back(place);
  }
  parts.push_back(std::format("tag {}", packet.tag));
  switch (packet.cls) {
    case N::kClassMemoryRead32:
    case N::kClassMemoryRead64:
    case N::kClassMemoryWrite32:
    case N::kClassMemoryWrite64: {
      const bool wide = packet.cls == N::kClassMemoryRead64 || packet.cls == N::kClassMemoryWrite64;
      std::string address = std::format("0x{:0{}X}", packet.address, wide ? 16 : 8);
      if (packet.data.empty()) {
        parts.push_back(std::format("{} at {}", sizeText(packet.length), address));
      } else {
        parts.push_back(std::move(address));
        appendData(packet.data, parts);
      }
      return;
    }
    case N::kClassMessage:
    case N::kClassMessageData:
      parts.push_back(std::format("code 0x{:02X}", packet.code));
      if (packet.cls == N::kClassMessage && packet.code == kLatencyMessage) {
        parts.push_back(latencyText(packet.specific));
      }
      if (!packet.data.empty()) appendData(packet.data, parts);
      return;
    case N::kClassOobMessage: return smbusParts(packet.data, parts);
    case N::kClassFlashRead:
    case N::kClassFlashErase: {
      const std::string what = packet.cls == N::kClassFlashRead ? sizeText(packet.length)
                                                                : eraseText(packet.length, targetFlash);
      parts.push_back(std::format("{} at 0x{:08X}", what, packet.address));
      return;
    }
    case N::kClassFlashWrite:
      parts.push_back(std::format("0x{:08X}", packet.address));
      return appendData(packet.data, parts);
    case N::kClassRpmcSecond: parts.push_back(sizeText(packet.length)); return;
    default:
      if (!packet.data.empty()) appendData(packet.data, parts);
      return;
  }
}

}
