/*
 * SPDX-License-Identifier: MIT
 */

#include "sent_serial.h"

#include <array>

#include "sent_pulse.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr size_t kFramesOfShortMessage = 16;
constexpr size_t kFramesOfEnhancedMessage = 18;
constexpr size_t kFirstFrameInCrc6 = 6;

uint32_t crc6Step(uint32_t crc, uint32_t bit) {
  constexpr uint32_t kPolynomialBelowTopBit = 0b011001;
  const uint32_t shifted = (crc << 1 | bit) & 0x3Fu;
  return (crc & 0x20u) != 0 ? shifted ^ kPolynomialBelowTopBit : shifted;
}

bool shortMessageHas(size_t frame, bool bit3) { return bit3 == (frame == 0); }

bool enhancedMessageHas(size_t frame, bool bit3) {
  if (frame < kFirstFrameInCrc6) return bit3;
  const bool isFixedZero = frame == 6 || frame == 12 || frame == 17;
  return !isFixedZero || !bit3;
}

}

std::optional<SentSerialMessage> SentSerialChannel::add(uint64_t begin, uint64_t end, uint32_t status) {
  frames_.push_back({begin, (status & 4u) != 0, (status & 8u) != 0});
  while (!frames_.empty() && !beginsLike(Kind::shortMessage) && !beginsLike(Kind::enhanced)) frames_.erase(frames_.begin());
  const bool isShort = frames_.size() == kFramesOfShortMessage && beginsLike(Kind::shortMessage);
  if (!isShort && frames_.size() != kFramesOfEnhancedMessage) return std::nullopt;
  SentSerialMessage message = isShort ? shortMessage() : enhancedMessage();
  message.begin = frames_.front().begin;
  message.end = end;
  frames_.clear();
  return message;
}

bool SentSerialChannel::beginsLike(Kind kind) const {
  if (kind == Kind::shortMessage && !readsShortMessages_) return frames_.empty();
  for (size_t i = 0; i < frames_.size(); ++i) {
    const bool bit3 = frames_[i].bit3;
    if (!(kind == Kind::enhanced ? enhancedMessageHas(i, bit3) : shortMessageHas(i, bit3))) return false;
  }
  return true;
}

uint32_t SentSerialChannel::bits(bool Frame::*line, size_t first, size_t count) const {
  uint32_t value = 0;
  for (size_t i = first; i < first + count; ++i) value = value << 1 | (frames_[i].*line ? 1u : 0u);
  return value;
}

SentSerialMessage SentSerialChannel::shortMessage() const {
  const uint32_t id = bits(&Frame::bit2, 0, 4), data = bits(&Frame::bit2, 4, 8);
  const std::array<uint8_t, 3> nibbles{static_cast<uint8_t>(id), static_cast<uint8_t>(data >> 4),
                                       static_cast<uint8_t>(data & 15u)};
  constexpr bool kLegacy = false;
  return {.id = id, .data = data, .idBits = 4, .dataBits = 8, .crcIsRight = sentCrc(nibbles, kLegacy) == bits(&Frame::bit2, 12, 4)};
}

SentSerialMessage SentSerialChannel::enhancedMessage() const {
  uint32_t crc = 0b010101;
  for (size_t i = kFirstFrameInCrc6; i < frames_.size(); ++i) {
    crc = crc6Step(crc6Step(crc, frames_[i].bit2 ? 1 : 0), frames_[i].bit3 ? 1 : 0);
  }
  for (int i = 0; i < 6; ++i) crc = crc6Step(crc, 0);
  const bool isRight = crc == bits(&Frame::bit2, 0, 6);
  const uint32_t data = bits(&Frame::bit2, 6, 12);
  const uint32_t upper = bits(&Frame::bit3, 8, 4), lower = bits(&Frame::bit3, 13, 4);
  const bool has16BitData = frames_[7].bit3;
  if (has16BitData) return {.id = upper, .data = lower << 12 | data, .idBits = 4, .dataBits = 16, .crcIsRight = isRight};
  return {.id = upper << 4 | lower, .data = data, .idBits = 8, .dataBits = 12, .crcIsRight = isRight};
}

}
