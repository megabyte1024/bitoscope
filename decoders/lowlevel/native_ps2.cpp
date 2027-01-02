/*
 * SPDX-License-Identifier: MIT
 */

#include "native_ps2.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <format>
#include <string_view>

#include "numbers_as_text.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::ValueFormat;

DecoderDeclaration NativePs2::declaration() const {
  DecoderDeclaration d;
  d.name = "ps2";
  d.display = "PS/2";
  d.version = "0.6.0";
  d.channels = {{.name = "clk", .description = "clock", .display = "CLK"},
                {.name = "data", .description = "data", .display = "DATA"}};
  d.options = {{.name = "show_bits",
                .description = "one annotation per bit",
                .defaultValue = "yes",
                .allowedValues = {"yes", "no"},
                .display = "Show bits"}};
  const auto add = [&d](uint32_t id, std::string_view name, AnnotationRole role, uint32_t row,
                        ValueFormat format = ValueFormat::none, uint32_t digits = 0) {
    d.classes.push_back(
        {.id = id, .name = std::string(name), .format = format, .hexDigits = digits, .role = role, .rows = {row}});
  };
  add(kClassFromDevice, "From device", AnnotationRole::data, kRowBytes, ValueFormat::hex, 2);
  add(kClassToDevice, "To device", AnnotationRole::data, kRowBytes, ValueFormat::hex, 2);
  add(kClassParity, "Wrong parity", AnnotationRole::error, kRowErrors);
  add(kClassNoAck, "No acknowledge", AnnotationRole::error, kRowErrors);
  add(kClassIncomplete, "Incomplete frame", AnnotationRole::error, kRowErrors);
  add(kClassStop, "Wrong stop bit", AnnotationRole::error, kRowErrors);
  add(kClassRequest, "Request to send", AnnotationRole::control, kRowBus);
  add(kClassHeld, "Clock held by host", AnnotationRole::info, kRowBus);
  add(kClassBit, "", AnnotationRole::bit, kRowBits, ValueFormat::decimal);
  d.rows = {{kRowBits, "Bits"}, {kRowBytes, "Bytes"}, {kRowBus, "Bus"}, {kRowErrors, "Errors"}};
  const auto output = [&d](std::string_view name, std::string_view description, std::string_view display) {
    d.outputs.push_back({.name = std::string(name),
                         .description = std::string(description),
                         .type = plugin::StreamType::words,
                         .width = 8,
                         .display = std::string(display),
                         .carries = "ps2"});
  };
  output("from_device", "bytes sent by device", "From device");
  output("to_device", "bytes sent by host", "To device");
  return d;
}

std::expected<void, std::string> NativePs2::check(const plugin::DecodeJob& job) const {
  if (job.sampleRateMilliHz == 0) return std::unexpected("capture has no sample rate");
  if (job.sampleRateMilliHz < kLowestRateMilliHz) {
    return std::unexpected(std::format("sample rate {} is too low for PS/2: at least {} is needed",
                                       display_text::formatFrequency(job.sampleRateMilliHz),
                                       display_text::formatFrequency(kLowestRateMilliHz)));
  }
  return {};
}

namespace {

constexpr uint64_t kNone = UINT64_MAX;

struct Ps2Times {
  uint64_t hostHold = 0;
  uint64_t cutGap = 0;
  uint64_t firstClock = 0;
  uint64_t quietBeforeStart = 0;
  uint64_t startDataLead = 0;

  explicit Ps2Times(uint64_t rateMilliHz) {
    constexpr uint64_t kMicrosecondsTimesMilli = 1'000'000'000;
    const auto samples = [rateMilliHz](uint64_t microseconds) {
      return (microseconds * rateMilliHz + kMicrosecondsTimesMilli - 1) / kMicrosecondsTimesMilli;
    };
    hostHold = samples(80);
    cutGap = samples(250);
    firstClock = samples(15'000);
    quietBeforeStart = samples(60);
    startDataLead = samples(50);
  }
};

class Ps2Job {
 public:
  Ps2Job(const Ps2Times& times, plugin::Annotations& out, plugin::StreamWriter fromDevice,
         plugin::StreamWriter toDevice, bool showBits)
      : times_(times), out_(out), fromDevice_(fromDevice), toDevice_(toDevice), showBits_(showBits) {}

  void start(bool clock, bool data) {
    clockLow_ = !clock;
    data_ = data;
  }

  void dataEdge(uint64_t at, bool high) {
    data_ = high;
    if (!high) dataFellAt_ = at;
  }

  void clockEdge(uint64_t at, bool high) {
    advance(at);
    endBit(at);
    if (high) {
      rise(at);
    } else {
      fall(at);
    }
    lastEdge_ = at;
  }

  void advance(uint64_t position) {
    if (position <= lastEdge_ && position != 0) return;
    if (bitFrom_ != kNone && position >= bitFrom_ + times_.hostHold) endBit(bitFrom_ + times_.hostHold);
    if (clockLow_) {
      if (!held_ && position - lastEdge_ >= times_.hostHold) hostHolds();
      return;
    }
    if (frame_ == Frame::none) return;
    const uint64_t limit = frame_ == Frame::requested ? times_.firstClock : times_.cutGap;
    if (position - lastEdge_ < limit) return;
    incomplete(lastEdge_ + limit);
    synced_ = false;
  }

  uint64_t oldestOpen() const {
    return (std::min)({bitFrom_, frame_ == Frame::none ? kNone : frameFrom_, clockLow_ ? lastEdge_ : kNone});
  }

  void finish(uint64_t samples) {
    advance(samples);
    endBit(samples);
    if (clockLow_ && held_) bus(lastEdge_, samples, NativePs2::kClassHeld);
    if (inFrame()) incomplete(samples);
  }

 private:
  enum class Frame { none, fromDevice, requested, toDevice };

  static constexpr uint32_t kDataBits = 8;
  static constexpr uint32_t kPulsesBeforeLast = 10;

  bool inFrame() const { return frame_ != Frame::none && (frame_ != Frame::fromDevice || count_ > 0); }

  void open(Frame frame, uint64_t at) {
    frame_ = frame;
    frameFrom_ = at;
    count_ = 0;
    byte_ = 0;
    ackPending_ = false;
    parityWrong_ = false;
    stopWrong_ = false;
  }

  void fall(uint64_t at) {
    const bool quiet = at - lastEdge_ >= times_.quietBeforeStart;
    const bool dataJustFell = dataFellAt_ != kNone && at - dataFellAt_ <= times_.startDataLead;
    clockLow_ = true;
    held_ = false;
    switch (frame_) {
      case Frame::none:
        if (!data_ && (synced_ || (quiet && dataJustFell))) {
          open(Frame::fromDevice, at);
          pulse_ = false;
        }
        return;
      case Frame::fromDevice:
        pulse_ = data_;
        if (count_ < kPulsesBeforeLast) return;
        openBit(at, data_);
        stopWrong_ = !data_;
        return byteRead(at + 1, false);
      case Frame::requested: frame_ = Frame::toDevice; return;
      case Frame::toDevice:
        if (count_ < kPulsesBeforeLast) return;
        ackPending_ = data_;
        if (data_) return;
        openBit(at, false);
        return byteRead(at + 1, false);
    }
  }

  void rise(uint64_t at) {
    clockLow_ = false;
    if (held_) return released(at);
    if (frame_ == Frame::fromDevice) {
      showBit(lastEdge_, at, pulse_);
      if (count_ > 0) take(count_ - 1, pulse_);
      ++count_;
    } else if (frame_ == Frame::toDevice) {
      if (ackPending_) {
        showBit(lastEdge_, at, true);
        return byteRead(at, true);
      }
      openBit(at, data_);
      take(count_, data_);
      ++count_;
    }
  }

  void released(uint64_t at) {
    bus(lastEdge_, at, data_ ? NativePs2::kClassHeld : NativePs2::kClassRequest);
    synced_ = true;
    if (data_) return;
    open(Frame::requested, at);
    openBit(at, false);
  }

  void hostHolds() {
    held_ = true;
    if (inFrame()) incomplete(lastEdge_ + times_.hostHold);
    frame_ = Frame::none;
  }

  void take(uint32_t place, bool bit) {
    if (place < kDataBits) {
      byte_ = byte_ | (bit ? 1u : 0u) << place;
    } else if (place == kDataBits) {
      parityWrong_ = (std::popcount(byte_) + (bit ? 1 : 0)) % 2 == 0;
    } else {
      stopWrong_ = !bit;
    }
  }

  void byteRead(uint64_t end, bool noAck) {
    const bool host = frame_ == Frame::toDevice;
    out_.emit(frameFrom_, end, NativePs2::kRowBytes, host ? NativePs2::kClassToDevice : NativePs2::kClassFromDevice,
              byte_);
    if (parityWrong_) error(end, NativePs2::kClassParity);
    if (noAck) error(end, NativePs2::kClassNoAck);
    if (stopWrong_) error(end, NativePs2::kClassStop);
    const bool damaged = parityWrong_ || stopWrong_ || noAck;
    (host ? toDevice_ : fromDevice_)
        .put(frameFrom_, end, plugin::kItemData, byte_, damaged ? plugin::kItemDamaged : 0);
    synced_ = !stopWrong_;
    frame_ = Frame::none;
    ackPending_ = false;
  }

  void incomplete(uint64_t end) {
    error(end, NativePs2::kClassIncomplete);
    (frame_ == Frame::fromDevice ? fromDevice_ : toDevice_)
        .put(end - 1, end, plugin::kItemBoundary, 0, plugin::kItemDamaged);
    frame_ = Frame::none;
    ackPending_ = false;
  }

  void error(uint64_t end, uint32_t cls) { out_.emit(frameFrom_, end, NativePs2::kRowErrors, cls, 0); }
  void bus(uint64_t from, uint64_t end, uint32_t cls) { out_.emit(from, end, NativePs2::kRowBus, cls, 0); }
  void showBit(uint64_t from, uint64_t end, bool bit) {
    if (showBits_) out_.emit(from, end, NativePs2::kRowBits, NativePs2::kClassBit, bit ? 1 : 0);
  }
  void openBit(uint64_t from, bool bit) {
    if (!showBits_) return;
    bitFrom_ = from;
    bit_ = bit;
  }
  void endBit(uint64_t end) {
    if (bitFrom_ == kNone) return;
    showBit(bitFrom_, end, bit_);
    bitFrom_ = kNone;
  }

  Ps2Times times_;
  plugin::Annotations& out_;
  plugin::StreamWriter fromDevice_;
  plugin::StreamWriter toDevice_;
  bool showBits_;

  bool clockLow_ = false;
  bool held_ = false;
  bool data_ = true;
  uint64_t lastEdge_ = 0;
  uint64_t dataFellAt_ = kNone;
  uint64_t bitFrom_ = kNone;
  bool bit_ = false;

  Frame frame_ = Frame::none;
  uint64_t frameFrom_ = 0;
  uint32_t count_ = 0;
  uint32_t byte_ = 0;
  bool pulse_ = false;
  bool synced_ = false;
  bool ackPending_ = false;
  bool parityWrong_ = false;
  bool stopWrong_ = false;
};

}

std::expected<void, std::string> NativePs2::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                   plugin::Annotations& out) {
  const auto clk = job.channel("clk");
  const auto data = job.channel("data");
  if (!clk || !data) return std::unexpected("PS/2 needs CLK and DATA");
  const auto fromDevice = out.output(job, "from_device");
  if (!fromDevice) return std::unexpected(fromDevice.error());
  const auto toDevice = out.output(job, "to_device");
  if (!toDevice) return std::unexpected(toDevice.error());
  Ps2Job ps2(Ps2Times(job.sampleRateMilliHz), out, *fromDevice, *toDevice, job.option("show_bits") == "yes");
  auto progress = [&ps2](uint64_t position) {
    ps2.advance(position);
    return ps2.oldestOpen();
  };
  input.onProgress(progress);

  const std::array<plugin::WatchedLine, 2> lines{{{*clk, plugin::Edge::any}, {*data, plugin::Edge::any}}};
  const auto end = plugin::forEachChange(
      input, lines, std::array<uint32_t, 0>{},
      [&ps2](uint32_t levels) {
        ps2.start((levels & 1u) != 0, (levels & 2u) != 0);
        return true;
      },
      [&ps2](const auto& c) {
        if (c.changed(1)) ps2.dataEdge(c.at(), c.after(1));
        if (c.changed(0)) ps2.clockEdge(c.at(), c.after(0));
        return true;
      });
  if (end) ps2.finish(*end);
  return {};
}

}
