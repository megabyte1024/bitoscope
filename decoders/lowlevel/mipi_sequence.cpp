/*
 * SPDX-License-Identifier: MIT
 */

#include "mipi_sequence.h"

#include <array>
#include <format>
#include <iterator>

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr std::array<MipiCode, 7> kCodes{{
    {MipiCommand::registerZeroWrite, 0b1, 1},
    {MipiCommand::registerWrite, 0b010, 3},
    {MipiCommand::registerRead, 0b011, 3},
    {MipiCommand::extendedWrite, 0b0000, 4},
    {MipiCommand::extendedRead, 0b0010, 4},
    {MipiCommand::longWrite, 0b00110, 5},
    {MipiCommand::longRead, 0b00111, 5},
}};

}

std::optional<MipiCode> mipiCodeOf(uint32_t firstBits, uint32_t count) {
  for (const MipiCode& known : kCodes) {
    if (known.bits == count && known.code == firstBits) return known;
  }
  if (count == kMipiCommandBits) return MipiCode{MipiCommand::other, firstBits, count};
  return std::nullopt;
}

void MipiSequence::start(uint64_t begin) {
  stop();
  frameBits_ = frameValue_ = frameOnes_ = 0;
  count_ = value_ = 0;
  lastBitBegin_ = begin;
}

void MipiSequence::stop() {
  parts_.clear();
  next_ = 0;
}

void MipiSequence::expectFrame(uint32_t fieldTag, uint32_t parityTag, bool fromTarget) {
  expect({MipiPartKind::field, fieldTag, kMipiByteBits, fromTarget});
  expect({MipiPartKind::parity, parityTag, 1, fromTarget});
}

void MipiSequence::expectTransfer(const MipiFrameTags& tags, const MipiTransfer& transfer) {
  if (transfer.addressBytes == 2) {
    expectFrame(tags.addressHigh, tags.addressParity);
    expectFrame(tags.addressLow, tags.addressParity);
  } else if (transfer.addressBytes == 1) {
    expectFrame(tags.address, tags.addressParity);
  }
  if (transfer.reads) expect({MipiPartKind::busPark});
  for (uint32_t i = 0; i < transfer.dataBytes; ++i) {
    expectFrame(transfer.reads ? tags.readData : tags.data, tags.dataParity, transfer.reads);
  }
  expect({MipiPartKind::busPark});
}

std::optional<MipiRead> MipiSequence::take(const MipiBit& bit) {
  if (!expects()) return std::nullopt;
  const MipiPart part = parts_[next_];
  const uint32_t level = bit.level ? 1u : 0u;
  lastBitBegin_ = bit.begin;
  if (count_ == 0) {
    begin_ = bit.begin;
    value_ = 0;
  }
  value_ = value_ << 1 | level;
  ++count_;
  if (part.kind != MipiPartKind::parity && part.kind != MipiPartKind::busPark) {
    if (frameBits_++ == 0) frameBegin_ = bit.begin;
    frameValue_ = frameValue_ << 1 | level;
    frameOnes_ += level;
  }

  MipiRead read{.part = part, .begin = begin_, .end = bit.end, .value = value_};
  if (part.kind == MipiPartKind::command) {
    const std::optional<MipiCode> code = mipiCodeOf(value_, count_);
    if (!code) return std::nullopt;
    read.code = *code;
  } else if (count_ < part.width) {
    return std::nullopt;
  }
  read.frameValue = frameValue_;
  read.frameBegin = frameBegin_;
  if (part.kind == MipiPartKind::parity) read.parityHolds = (frameOnes_ + level) % 2 == 1;
  if (part.kind == MipiPartKind::parity || part.kind == MipiPartKind::busPark) {
    frameBits_ = frameValue_ = frameOnes_ = 0;
  }
  ++next_;
  count_ = 0;
  return read;
}

std::string mipiBytesText(std::span<const std::optional<uint8_t>> bytes) {
  std::string text;
  for (const std::optional<uint8_t>& byte : bytes) {
    if (byte) {
      std::format_to(std::back_inserter(text), " {:02X}", *byte);
    } else {
      text += " --";
    }
  }
  return text;
}

}
