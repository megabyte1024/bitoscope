/*
 * SPDX-License-Identifier: MIT
 */

#include "sent_line.h"

#include <algorithm>
#include <array>
#include <format>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "native_sent.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kNibbleEndsWithinTicks = 28;
constexpr uint64_t kNoPulseOfMessageTicks = 60;
constexpr uint64_t kNoChangedCalibrationTicks = 71;

using Nibbles = std::span<const uint8_t>;

uint32_t numberOf(Nibbles nibbles) {
  uint32_t number = 0;
  for (const uint8_t nibble : nibbles) number = number << 4 | nibble;
  return number;
}

std::string digitsOf(Nibbles nibbles) {
  std::string text;
  for (const uint8_t nibble : nibbles) std::format_to(std::back_inserter(text), "{}{:X}", text.empty() ? "" : " ", nibble);
  return text;
}

std::string channelsOf(SentFormat format, Nibbles n) {
  const bool holdsThreeBitsEach = std::ranges::all_of(n, [](uint8_t nibble) { return nibble < 8; });
  if (format == SentFormat::highSpeed && n.size() == 4 && holdsThreeBitsEach) {
    return std::format("0x{:03X}", n[0] << 9 | n[1] << 6 | n[2] << 3 | n[3]);
  }
  if (n.size() != 6) return {};
  if (format == SentFormat::secureSensor) return std::format("0x{:03X}, counter: 0x{:02X}", numberOf(n.first(3)), numberOf(n.subspan(3, 2)));
  const std::array<uint8_t, 3> channel2{n[5], n[4], n[3]};
  if (format == SentFormat::twoChannels) return std::format("0x{:03X}, channel 2: 0x{:03X}", numberOf(n.first(3)), numberOf(channel2));
  return {};
}

SentFormat formatOf(std::string_view name) {
  if (name == "two_channels") return SentFormat::twoChannels;
  if (name == "secure_sensor") return SentFormat::secureSensor;
  return name == "high_speed" ? SentFormat::highSpeed : SentFormat::nibbles;
}

}

SentSetup::SentSetup(const plugin::DecodeJob& job)
    : reading{.timing = SentTiming(job.sampleRateMilliHz, static_cast<uint64_t>(job.optionInt("tick_ns").value_or(0))),
              .dataNibbles = std::nullopt,
              .withoutPause = job.option("pause_pulse") != "yes",
              .withPause = job.option("pause_pulse") != "no",
              .legacyCrc = job.option("crc") == "legacy"},
      format(formatOf(job.option("format"))),
      serialMessages(job.option("serial") != "none") {
  if (const auto count = job.optionInt("data_nibbles")) reading.dataNibbles = static_cast<size_t>(*count);
}

uint64_t SentSetup::lateSamples() const {
  const uint64_t nibbles = reading.dataNibbles.value_or(kSentMostDataNibbles) + 2;
  const uint64_t pause = reading.withPause ? kSentLongestPauseTicks + 1 : 0;
  const uint64_t ticks = 2 * (kSentCalibrationTicks + nibbles * kNibbleEndsWithinTicks + pause);
  return ticks * reading.timing.longestCalibration / kSentCalibrationTicks + 1;
}

void SentLine::fall(uint64_t at) {
  advance(at);
  const std::optional<uint64_t> begin = std::exchange(lastFall_, at);
  quiet_ = false;
  if (begin) take({*begin, at});
}

void SentLine::advance(uint64_t position) {
  if (!lastFall_ || quiet_) return;
  const uint64_t open = position - *lastFall_;
  if (searching_) {
    if (!lastsLongerThanTicks(open, kSentLongestPauseTicks + 1, setup_.reading.timing.longestCalibration)) return;
    search_.clear();
    quiet_ = true;
  } else if (!messageRead_) {
    if (lastsLongerThanTicks(open, kNoPulseOfMessageTicks, calibration_)) cutMessage(*lastFall_);
  } else if (behindCrc_) {
    if (!lastsLongerThanTicks(open, kNoChangedCalibrationTicks, calibration_)) return;
    const SentPulse first = *std::exchange(behindCrc_, std::nullopt);
    if (isCalibrationWithoutPause(first)) {
      beginMessage(first);
      cutMessage(*lastFall_);
    } else {
      noCalibration(first);
    }
  } else if (lastsLongerThanTicks(open, kSentLongestPauseTicks + 1, calibration_)) {
    loseMessages();
    quiet_ = true;
  }
}

void SentLine::take(const SentPulse& pulse) {
  if (!searching_) {
    messageRead_ ? readBehindCrc(pulse) : readNibble(pulse);
    return;
  }
  const std::optional<SentFound> found = search_.add(pulse);
  if (!found) return;
  search_.clear();
  searching_ = false;
  dataNibbles_ = found->dataNibbles;
  calibration_ = found->pulses.front().length();
  beginMessage(found->pulses.front());
  for (const SentPulse& seen : std::span(found->pulses).subspan(1)) take(seen);
}

void SentLine::readNibble(const SentPulse& pulse) {
  if (!isSentNibble(pulse.length(), calibration_)) {
    if (isSameCalibration(pulse.length(), calibration_)) {
      cutMessage(pulse.begin);
    } else {
      emitText(pulse.begin, pulse.end, NativeSent::kRowErrors, NativeSent::kClassNibbleOutOfRange,
               std::format("{} ticks", sentTicks(pulse.length(), calibration_)));
      breakMessage(pulse.begin);
    }
    take(pulse);
    return;
  }
  const uint8_t nibble = sentNibble(pulse.length(), calibration_);
  const auto show = [&](uint32_t cls) { out_.emit(pulse.begin, pulse.end, NativeSent::kRowPulses, cls, nibble); };
  nibbles_.push_back(nibble);
  if (nibbles_.size() == 1) {
    show(NativeSent::kClassStatus);
    messages_.put(messageBegin_, pulse.end, plugin::kItemBegin, nibble);
  } else if (nibbles_.size() <= dataNibbles_ + 1) {
    show(NativeSent::kClassData);
    messages_.put(pulse.begin, pulse.end, plugin::kItemData, nibble);
    lastDataBegin_ = pulse.begin;
  } else {
    show(NativeSent::kClassCrc);
    endMessage(pulse);
  }
}

void SentLine::readBehindCrc(const SentPulse& pulse) {
  if (!setup_.reading.withPause) {
    if (mayBeCalibration(pulse)) {
      beginMessage(pulse);
    } else {
      noCalibration(pulse);
    }
    return;
  }
  if (!behindCrc_) {
    behindCrc_ = pulse;
    return;
  }
  const SentPulse first = *std::exchange(behindCrc_, std::nullopt);
  const bool isStatusBehindChangedCalibration =
      setup_.reading.withoutPause && mayBeCalibration(first) && isSentNibble(pulse.length(), first.length());
  const bool isWrongStatusBehindCalibration =
      isCalibrationWithoutPause(first) && !isSameCalibration(pulse.length(), calibration_);
  if (isStatusBehindChangedCalibration || isWrongStatusBehindCalibration) {
    beginMessage(first);
    readNibble(pulse);
  } else if (isSentPause(first.length(), calibration_) && mayBeCalibration(pulse)) {
    out_.emit(first.begin, first.end, NativeSent::kRowPulses, NativeSent::kClassPause, 0);
    beginMessage(pulse);
  } else {
    noCalibration(first);
    take(pulse);
  }
}

bool SentLine::isCalibrationWithoutPause(const SentPulse& behindCrc) const {
  return setup_.reading.withoutPause && isSameCalibration(behindCrc.length(), calibration_) &&
         setup_.reading.timing.mayBeCalibration(behindCrc.length());
}

bool SentLine::mayBeCalibration(const SentPulse& pulse) const {
  const uint64_t length = pulse.length();
  const uint64_t difference = length > calibration_ ? length - calibration_ : calibration_ - length;
  return difference * 4 <= calibration_ && setup_.reading.timing.mayBeCalibration(length);
}

void SentLine::beginMessage(const SentPulse& calibration) {
  const uint64_t length = calibration.length();
  if (!isSameCalibration(length, calibration_)) {
    const uint64_t difference = length > calibration_ ? length - calibration_ : calibration_ - length;
    const uint64_t tenths = difference * 1000 / calibration_;
    emitText(calibration.begin, calibration.end, NativeSent::kRowErrors, NativeSent::kClassCalibrationChanged,
             std::format("{}.{} %", tenths / 10, tenths % 10));
    serial_.clear();
  }
  out_.emit(calibration.begin, calibration.end, NativeSent::kRowPulses, NativeSent::kClassCalibration, 0);
  calibration_ = length;
  messageBegin_ = calibration.begin;
  messageRead_ = false;
  nibbles_.clear();
}

void SentLine::endMessage(const SentPulse& crc) {
  messageRead_ = true;
  const Nibbles data = Nibbles(nibbles_).subspan(1, dataNibbles_);
  const std::string channels = channelsOf(setup_.format, data);
  emitText(messageBegin_, crc.end, NativeSent::kRowMessages,
           channels.empty() ? NativeSent::kClassMessage : NativeSent::kClassChannels, channels.empty() ? digitsOf(data) : channels);
  const bool crcIsRight = sentCrc(data, setup_.reading.legacyCrc) == nibbles_.back();
  messages_.put(crc.begin, crc.end, plugin::kItemBoundary, 0, crcIsRight ? 0u : plugin::kItemDamaged);
  if (!crcIsRight) {
    out_.emit(crc.begin, crc.end, NativeSent::kRowErrors, NativeSent::kClassWrongCrc, 0);
    serial_.clear();
    return;
  }
  if (setup_.format == SentFormat::secureSensor && !channels.empty() && (data[0] ^ data[5]) != 15) {
    out_.emit(lastDataBegin_, crc.begin, NativeSent::kRowErrors, NativeSent::kClassWrongInvertedNibble, 0);
  }
  if (!setup_.serialMessages) return;
  const std::optional<SentSerialMessage> message = serial_.add(messageBegin_, crc.end, nibbles_.front());
  if (!message) return;
  if (!message->crcIsRight) {
    out_.emit(message->begin, message->end, NativeSent::kRowErrors, NativeSent::kClassWrongSerialCrc, 0);
    return;
  }
  emitText(message->begin, message->end, NativeSent::kRowSerial, NativeSent::kClassSerialMessage,
           std::format("ID 0x{:0{}X}, data 0x{:0{}X}", message->id, message->idBits / 4, message->data, message->dataBits / 4));
  out_.emit(message->begin, message->end, NativeSent::kRowSerialId, NativeSent::kClassSerialId, message->id);
}

void SentLine::cutMessage(uint64_t at) {
  out_.emit(messageBegin_, at, NativeSent::kRowErrors, NativeSent::kClassMessageCut, 0);
  breakMessage(at);
}

void SentLine::breakMessage(uint64_t at) {
  if (!nibbles_.empty()) messages_.put(at, at + 1, plugin::kItemBoundary, 0, plugin::kItemDamaged);
  loseMessages();
}

void SentLine::noCalibration(const SentPulse& behindCrc) {
  out_.emit(behindCrc.begin, behindCrc.end, NativeSent::kRowErrors, NativeSent::kClassNoCalibration, 0);
  loseMessages();
  take(behindCrc);
}

void SentLine::loseMessages() {
  searching_ = true;
  messageRead_ = false;
  behindCrc_.reset();
  nibbles_.clear();
  serial_.clear();
}

uint64_t SentLine::oldestOpenAt(uint64_t position) {
  advance(position);
  uint64_t oldest = serial_.oldestOpen();
  const auto isOpenFrom = [&oldest](std::optional<uint64_t> begin) {
    if (begin) oldest = (std::min)(oldest, *begin);
  };
  if (!quiet_) isOpenFrom(lastFall_);
  if (searching_) {
    isOpenFrom(search_.begin());
  } else if (!messageRead_) {
    isOpenFrom(messageBegin_);
  } else if (behindCrc_) {
    isOpenFrom(behindCrc_->begin);
  }
  return oldest;
}

void SentLine::finish(uint64_t end) {
  advance(end);
  if (!searching_ && !nibbles_.empty() && !messageRead_) {
    messages_.put(end - 1, end, plugin::kItemBoundary, 0, plugin::kItemDamaged);
  }
}

void SentLine::emitText(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, std::string_view text) {
  out_.emitBytes(begin, end, row, cls, std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
}

}
