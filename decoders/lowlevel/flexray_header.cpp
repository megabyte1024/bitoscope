/*
 * SPDX-License-Identifier: MIT
 */

#include "flexray_header.h"

namespace bitoscope::decoders_lowlevel {

namespace {

struct CrcRule {
  uint32_t width = 0;
  uint32_t polynomial = 0;
  uint32_t initial = 0;
};

constexpr CrcRule kHeaderCrcRule{11, 0x385, 0x1A};
constexpr CrcRule kChannelACrcRule{24, 0x5D6DCB, 0xFEDCBA};
constexpr CrcRule kChannelBCrcRule{24, 0x5D6DCB, 0xABCDEF};

uint32_t bitAt(std::span<const uint8_t> bytes, size_t index) { return bytes[index / 8] >> (7 - index % 8) & 1u; }

uint32_t crcOfBits(std::span<const uint8_t> bytes, size_t from, size_t to, const CrcRule& rule) {
  const uint32_t mask = (uint32_t{1} << rule.width) - 1;
  uint32_t crc = rule.initial;
  for (size_t i = from; i < to; ++i) {
    const uint32_t apply = bitAt(bytes, i) ^ (crc >> (rule.width - 1));
    crc = (crc << 1) & mask;
    if (apply != 0) crc ^= rule.polynomial;
  }
  return crc;
}

}

uint32_t FlexrayHeader::value(FlexrayField field) const {
  uint32_t value = 0;
  for (size_t i = field.first; has(field) && i < field.first + field.count; ++i) value = value << 1 | bitAt(bytes_, i);
  return value;
}

uint32_t flexrayHeaderCrc(std::span<const uint8_t> bytes) {
  return crcOfBits(bytes, kFlexraySync.first, kFlexrayLength.first + kFlexrayLength.count, kHeaderCrcRule);
}

uint32_t flexrayFrameCrc(std::span<const uint8_t> bytes, FlexrayChannel channel) {
  return crcOfBits(bytes, 0, 8 * bytes.size(), channel == FlexrayChannel::b ? kChannelBCrcRule : kChannelACrcRule);
}

uint32_t flexrayFrameCrcOf(std::span<const uint8_t> frame) {
  const auto crc = frame.last(kFlexrayCrcBytes);
  return static_cast<uint32_t>(crc[0]) << 16 | static_cast<uint32_t>(crc[1]) << 8 | crc[2];
}

}
