/*
 * SPDX-License-Identifier: MIT
 */

#include "psi5_frame.h"

#include <algorithm>
#include <array>
#include <format>
#include <string>
#include <utility>

#include "native_psi5.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr size_t kSlots = 6;
constexpr uint32_t kSignalBits = 10;
constexpr int kLargestValue = 480;
constexpr int kFirstBlockId = -512;
constexpr int kFirstDataNibble = -496;

constexpr std::array<std::pair<int, uint32_t>, 7> kNamedCodes{{{481, NativePsi5::kClassResponseOk},
                                                              {482, NativePsi5::kClassResponseError},
                                                              {486, NativePsi5::kClassSensorReadyUnlocked},
                                                              {487, NativePsi5::kClassSensorReady},
                                                              {488, NativePsi5::kClassSensorBusy},
                                                              {489, NativePsi5::kClassServiceMode},
                                                              {500, NativePsi5::kClassSensorDefect}}};

uint32_t bitsOption(const plugin::DecodeJob& job, std::string_view name, uint32_t absent) {
  return static_cast<uint32_t>(job.optionInt(name).value_or(absent));
}

uint32_t leastSignificantFirst(std::span<const uint8_t> bits) {
  uint32_t value = 0;
  for (size_t i = 0; i < bits.size(); ++i) value |= uint32_t{bits[i]} << i;
  return value;
}

uint32_t mostSignificantFirst(std::span<const uint8_t> bits) {
  uint32_t value = 0;
  for (const uint8_t bit : bits) value = value << 1 | bit;
  return value;
}

int topTenBits(uint32_t code, uint32_t width) {
  const auto top = static_cast<int>(code >> (width - kSignalBits));
  return top < 512 ? top : top - 1024;
}

bool isSensorSignal(int value) { return value >= -kLargestValue && value <= kLargestValue; }

std::string dataText(uint32_t code, uint32_t width) {
  if (!isSensorSignal(topTenBits(code, width))) return std::format("0x{:0{}X}", code, (width + 3) / 4);
  const int64_t whole = int64_t{1} << width;
  return std::to_string(code < whole / 2 ? int64_t{code} : int64_t{code} - whole);
}

uint32_t crc3(std::span<const uint8_t> payload) {
  constexpr uint32_t kPolynomialBelowTopBit = 0b011;
  uint32_t crc = 0b111;
  const auto step = [&crc](uint32_t bit) {
    const uint32_t shifted = (crc << 1 | bit) & 7u;
    crc = (crc & 4u) != 0 ? shifted ^ kPolynomialBelowTopBit : shifted;
  };
  for (const uint8_t bit : payload) step(bit);
  for (int i = 0; i < 3; ++i) step(0);
  return crc;
}

bool checkIsRight(std::span<const uint8_t> payload, std::span<const uint8_t> check, bool crc) {
  if (crc) return mostSignificantFirst(check) == crc3(payload);
  return (std::ranges::count(payload, 1) + check[0]) % 2 == 0;
}

}

Psi5Layout::Psi5Layout(const plugin::DecodeJob& job)
    : dataBits(bitsOption(job, "data_bits", 10)),
      dataBBits(bitsOption(job, "data_b_bits", 0)),
      statusBits(bitsOption(job, "status_bits", 0)),
      controlBits(bitsOption(job, "frame_control_bits", 0)),
      messagingBits(job.option("messaging") == "yes" ? 2 : 0),
      crc(job.option("error_check") == "crc") {}

uint32_t Psi5Layout::payloadBits() const { return messagingBits + controlBits + statusBits + dataBBits + dataBits; }

uint32_t Psi5Layout::frameBits() const { return 2 + payloadBits() + (crc ? 3 : 1); }

uint64_t Psi5Frame::beginOf(size_t bit) const {
  // WHY: Half of longer bit time would reach into frame before, and results would be told out of order.
  return (std::max)(middles[bit] - halfBit, previousEnd);
}

Psi5Frames::Psi5Frames(const Psi5Layout& layout, uint64_t sampleRateMilliHz, bool hasSync, plugin::Annotations& out,
                       plugin::StreamWriter words)
    : layout_(layout),
      rateMilliHz_(sampleRateMilliHz),
      longestPause_(sampleRateMilliHz / 100'000),
      hasSync_(hasSync),
      out_(out),
      words_(words),
      channels_(kSlots, SentSerialChannel(false)) {}

void Psi5Frames::syncPulse(uint64_t at) {
  // WHY: Serial message of slot that falls silent would stay open for ever and hold settled mark.
  for (size_t slot = slotsSincePulse_; slot < channels_.size(); ++slot) channels_[slot].clear();
  pulse_ = at;
  slotsSincePulse_ = 0;
}

Psi5Slot Psi5Frames::takeSlot() { return {pulse_, slotsSincePulse_++}; }

void Psi5Frames::bitsOnly(const Psi5Frame& frame, uint64_t limit) {
  for (size_t i = 0; i < frame.bits.size(); ++i) {
    const uint64_t end = (std::min)(frame.endOf(i), limit);
    out_.emit(frame.beginOf(i), end, NativePsi5::kRowBits, NativePsi5::kClassBit, frame.bits[i]);
  }
}

void Psi5Frames::take(const Psi5Frame& frame) {
  forgetSerialAfterPause(frame.begin());
  bitsOnly(frame, frame.end());
  slotDelay(frame);
  lastFrameEnd_ = frame.end();
  const size_t count = frame.bits.size();
  if (count != layout_.frameBits()) {
    fail(frame.begin(), frame.end(),
         count < layout_.frameBits() ? NativePsi5::kClassFrameTooShort : NativePsi5::kClassFrameTooLong, count);
  } else if (!readFields(frame)) {
    fail(frame.begin(), frame.end(), layout_.crc ? NativePsi5::kClassWrongCrc : NativePsi5::kClassWrongParity);
  }
}

void Psi5Frames::slotDelay(const Psi5Frame& frame) {
  const std::optional<uint64_t> pulse = frame.slot.pulse;
  if (!pulse || *pulse > frame.begin() || frame.begin() - *pulse > longestPause_) return;
  const uint64_t microseconds = ((frame.begin() - *pulse) * 1'000'000'000 + rateMilliHz_ / 2) / rateMilliHz_;
  out_.emit(frame.begin(), frame.end(), NativePsi5::kRowSlots, NativePsi5::kClassSlotDelay, microseconds);
}

bool Psi5Frames::readFields(const Psi5Frame& frame) {
  const std::span<const uint8_t> bits(frame.bits);
  out_.emit(frame.beginOf(0), frame.endOf(1), NativePsi5::kRowFields, NativePsi5::kClassStart, 0);
  size_t at = 2;
  const auto next = [&](uint32_t width) {
    const uint32_t value = leastSignificantFirst(bits.subspan(at, width));
    at += width;
    return value;
  };
  const auto field = [&](uint32_t width, uint32_t cls) {
    if (width == 0) return uint32_t{0};
    const size_t first = at;
    const uint32_t value = next(width);
    out_.emit(frame.beginOf(first), frame.endOf(at - 1), NativePsi5::kRowFields, cls, value);
    return value;
  };
  const uint32_t messaging = field(layout_.messagingBits, NativePsi5::kClassMessaging);
  field(layout_.controlBits, NativePsi5::kClassFrameControl);
  field(layout_.statusBits, NativePsi5::kClassStatus);
  field(layout_.dataBBits, NativePsi5::kClassDataB);
  const size_t firstData = at;
  const uint32_t code = next(layout_.dataBits);
  emitText(frame.beginOf(firstData), frame.endOf(at - 1), NativePsi5::kRowFields, NativePsi5::kClassDataA,
           dataText(code, layout_.dataBits));

  const std::span<const uint8_t> check = bits.subspan(at);
  out_.emit(frame.beginOf(at), frame.end(), NativePsi5::kRowFields,
            layout_.crc ? NativePsi5::kClassCrc : NativePsi5::kClassParity, mostSignificantFirst(check));
  if (!checkIsRight(bits.subspan(2, layout_.payloadBits()), check, layout_.crc)) return false;
  data(frame, code);
  if (layout_.messagingBits != 0) serial(frame, messaging);
  return true;
}

void Psi5Frames::data(const Psi5Frame& frame, uint32_t code) {
  const int value = topTenBits(code, layout_.dataBits);
  uint32_t cls = NativePsi5::kClassReservedCode;
  uint64_t number = static_cast<uint64_t>(value & 0x3FF);
  if (isSensorSignal(value)) {
    cls = NativePsi5::kClassData;
    number = code;
  } else if (value < kFirstDataNibble) {
    cls = NativePsi5::kClassBlockId;
    number = static_cast<uint64_t>(value - kFirstBlockId + 1);
  } else if (value < 0) {
    cls = NativePsi5::kClassDataNibble;
    number = static_cast<uint64_t>(value - kFirstDataNibble);
  } else if (const auto named = std::ranges::find(kNamedCodes, value, &std::pair<int, uint32_t>::first);
             named != kNamedCodes.end()) {
    cls = named->second;
  }
  out_.emit(frame.begin(), frame.end(), NativePsi5::kRowFrames, cls, number);
  words_.put(frame.begin(), frame.end(), plugin::kItemData, code);
}

void Psi5Frames::serial(const Psi5Frame& frame, uint32_t messaging) {
  if (hasSync_ && (!frame.slot.pulse || frame.slot.number >= channels_.size())) return;
  SentSerialChannel& channel = channels_[hasSync_ ? frame.slot.number : 0];
  const uint32_t asStatusNibble = messaging << 2;
  const std::optional<SentSerialMessage> message = channel.add(frame.begin(), frame.end(), asStatusNibble);
  if (!message) return;
  if (!message->crcIsRight) {
    out_.emit(message->begin, message->end, NativePsi5::kRowErrors, NativePsi5::kClassWrongSerialCrc, 0);
    return;
  }
  out_.emit(message->begin, message->end, NativePsi5::kRowSerialId, NativePsi5::kClassSerialId, message->id);
  emitText(message->begin, message->end, NativePsi5::kRowSerial, NativePsi5::kClassSerialMessage,
           std::format("ID 0x{:0{}X}, data 0x{:0{}X}", message->id, message->idBits / 4, message->data,
                       message->dataBits / 4));
}

void Psi5Frames::fail(uint64_t begin, uint64_t end, uint32_t cls, uint64_t value) {
  out_.emit(begin, end, NativePsi5::kRowErrors, cls, value);
  words_.put(end - 1, end, plugin::kItemBoundary, 0, plugin::kItemDamaged);
  lastFrameEnd_ = end;
  forgetSerial();
}

void Psi5Frames::gapTooShort(uint64_t begin, uint64_t end) {
  out_.emit(begin, end, NativePsi5::kRowErrors, NativePsi5::kClassGapTooShort, 0);
  // WHY: Serial message that spans this error would be told after it although it begins before it.
  forgetSerial();
}

void Psi5Frames::cutAtEnd(uint64_t samples) {
  words_.put(samples - 1, samples, plugin::kItemBoundary, 0, plugin::kItemDamaged);
}

void Psi5Frames::forgetSerial() {
  for (SentSerialChannel& channel : channels_) channel.clear();
}

void Psi5Frames::forgetSerialAfterPause(uint64_t nextFrameBegin) {
  if (nextFrameBegin > lastFrameEnd_ && nextFrameBegin - lastFrameEnd_ > longestPause_) forgetSerial();
}

uint64_t Psi5Frames::oldestOpenAt(uint64_t nextFrameBegin) {
  forgetSerialAfterPause(nextFrameBegin);
  uint64_t oldest = UINT64_MAX;
  for (const SentSerialChannel& channel : channels_) oldest = (std::min)(oldest, channel.oldestOpen());
  return oldest;
}

void Psi5Frames::emitText(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, std::string_view text) {
  out_.emitBytes(begin, end, row, cls, std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
}

}
