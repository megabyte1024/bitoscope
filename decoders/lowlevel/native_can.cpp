/*
 * SPDX-License-Identifier: MIT
 */

#include "native_can.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "can_frame.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::OptionType;
using plugin::ValueFormat;

DecoderDeclaration NativeCan::declaration() const {
  DecoderDeclaration d;
  d.name = "can";
  d.display = "CAN";
  d.version = "0.6.0";
  d.channels = {{.name = "can_rx", .description = "receive line, high when idle", .display = "CAN RX"}};
  d.options = {
      {.name = "nominal_bitrate",
       .description = "bits per second",
       .type = OptionType::integer,
       .defaultValue = "500000",
       .min = 1'000,
       .max = 1'000'000,
       .display = "Bit rate"},
      {.name = "fast_bitrate",
       .description = "bits per second of data in CAN FD frames that switch rate",
       .type = OptionType::integer,
       .defaultValue = "2000000",
       .min = 1'000,
       .max = 15'000'000,
       .display = "CAN FD data bit rate"},
      {.name = "sample_point",
       .description = "place in bit where level is read, in percent",
       .type = OptionType::integer,
       .defaultValue = "75",
       .min = 50,
       .max = 90,
       .display = "Sample point"},
      {.name = "invert",
       .description = "invert line",
       .defaultValue = "no",
       .allowedValues = {"no", "yes"},
       .display = "Invert"},
      {.name = "show_bits",
       .description = "one annotation per bit of line",
       .defaultValue = "yes",
       .allowedValues = {"yes", "no"},
       .display = "Show bits"},
  };
  const auto field = [](uint32_t id, std::string_view name, AnnotationRole role, ValueFormat format = ValueFormat::none,
                        uint32_t digits = 0) {
    return plugin::AnnotationClass{
        .id = id, .name = std::string(name), .format = format, .hexDigits = digits, .role = role, .rows = {kRowFields}};
  };
  const auto fault = [](uint32_t id, std::string_view name, AnnotationRole role = AnnotationRole::error) {
    return plugin::AnnotationClass{.id = id, .name = std::string(name), .role = role, .rows = {kRowErrors}};
  };
  d.classes = {
      field(kClassStart, "Start", AnnotationRole::start),
      field(kClassId, "ID", AnnotationRole::address, ValueFormat::hex, 3),
      field(kClassExtendedId, "Extended ID", AnnotationRole::address, ValueFormat::hex, 8),
      field(kClassRemote, "Remote frame", AnnotationRole::control),
      field(kClassFd, "CAN FD", AnnotationRole::control),
      field(kClassRateSwitch, "Rate switch", AnnotationRole::control),
      field(kClassErrorPassive, "Error passive", AnnotationRole::info),
      field(kClassLength, "Length", AnnotationRole::control, ValueFormat::decimal),
      field(kClassData, "", AnnotationRole::data, ValueFormat::hex, 2),
      field(kClassStuffCount, "Stuff count", AnnotationRole::info, ValueFormat::decimal),
      field(kClassCrc, "CRC", AnnotationRole::info, ValueFormat::hex, 4),
      field(kClassAck, "ACK", AnnotationRole::ok),
      field(kClassNoAck, "No ACK", AnnotationRole::error),
      field(kClassEnd, "End", AnnotationRole::stop),
      fault(kClassFalseStart, "False start"),
      fault(kClassStuffError, "Stuff error"),
      fault(kClassFormError, "Form error"),
      fault(kClassCrcError, "CRC error"),
      fault(kClassStuffCountError, "Stuff count error"),
      fault(kClassErrorFrame, "Error frame"),
      fault(kClassOverloadFrame, "Overload frame", AnnotationRole::control),
      fault(kClassFrameCutOff, "Frame cut off"),
      fault(kClassRateTooLow, "Sample rate too low for data"),
      fault(kClassXl, "CAN XL, not decoded", AnnotationRole::info),
      fault(kClassNotDecoded, "Not decoded", AnnotationRole::info),
      {.id = kClassBit, .format = ValueFormat::decimal, .role = AnnotationRole::bit, .rows = {kRowBits}},
      {.id = kClassStuffBit,
       .name = "Stuff bit",
       .format = ValueFormat::decimal,
       .role = AnnotationRole::control,
       .rows = {kRowBits}},
  };
  d.outputs = {{.name = "frames",
                .description = "ID, bytes and end of each frame",
                .type = plugin::StreamType::packets,
                .width = 8,
                .display = "Frames",
                .carries = "can"}};
  d.rows = {{kRowBits, "Bits"}, {kRowFields, "Fields"}, {kRowErrors, "Errors"}};
  return d;
}

std::expected<void, std::string> NativeCan::check(const plugin::DecodeJob& job) const {
  if (job.sampleRateMilliHz == 0) return std::unexpected("capture has no sample rate");
  const uint64_t bitRate = static_cast<uint64_t>(job.optionInt("nominal_bitrate").value_or(0));
  if (job.sampleRateMilliHz < kSamplesPerBit * 1000 * bitRate) {
    return std::unexpected(std::format("sample rate {} Hz is too low for {} bit/s: at least {} times bit rate is needed",
                                       job.sampleRateMilliHz / 1000, bitRate, kSamplesPerBit));
  }
  return {};
}

namespace {

constexpr uint64_t kMostHalfBitsOfFrame = 1600;
constexpr size_t kMostEdgesOfFrame = 1200;
constexpr uint64_t kHalfBitsOfPause = 17;
constexpr uint64_t kHalfBitsOfHeldLow = 32;
constexpr uint64_t kMostHalfBitsOfTail = 30;

CanTiming timingOf(const plugin::DecodeJob& job) {
  const auto bitLength = [&job](std::string_view option) {
    const uint64_t perSecond = static_cast<uint64_t>(job.optionInt(option).value_or(1));
    return (job.sampleRateMilliHz << CanTiming::kFractionBits) / (perSecond * 1000);
  };
  CanTiming t;
  t.slowBit = bitLength("nominal_bitrate");
  t.fastBit = bitLength("fast_bitrate");
  t.samplePointPercent = static_cast<uint32_t>(job.optionInt("sample_point").value_or(75));
  return t;
}

class FrameOutput {
 public:
  explicit FrameOutput(plugin::StreamWriter writer) : writer_(writer) {}

  void put(const CanReading& reading) const {
    if (!writer_) return;
    const auto shown = [&reading](uint32_t cls) -> const CanMark* {
      const auto found = std::ranges::find_if(
          reading.marks, [cls](const CanMark& m) { return m.row == NativeCan::kRowFields && m.cls == cls; });
      return found != reading.marks.end() ? &*found : nullptr;
    };
    const CanMark* start = shown(NativeCan::kClassStart);
    const CanMark* extended = shown(NativeCan::kClassExtendedId);
    const CanMark* id = extended != nullptr ? extended : shown(NativeCan::kClassId);
    const CanMark* length = shown(NativeCan::kClassLength);
    if (start == nullptr || id == nullptr || length == nullptr) return;

    uint64_t header = id->value | length->value << NativeCan::kHeaderLengthShift;
    if (extended != nullptr) header |= NativeCan::kHeaderExtended;
    if (shown(NativeCan::kClassRemote) != nullptr) header |= NativeCan::kHeaderRemote;
    if (shown(NativeCan::kClassFd) != nullptr) header |= NativeCan::kHeaderFd;
    if (shown(NativeCan::kClassRateSwitch) != nullptr) header |= NativeCan::kHeaderRateSwitch;
    if (shown(NativeCan::kClassErrorPassive) != nullptr) header |= NativeCan::kHeaderErrorPassive;
    writer_.put(start->begin, id->end, plugin::kItemBegin, header);

    uint64_t last = length->end;
    for (const CanMark& m : reading.marks) {
      if (m.row != NativeCan::kRowFields || m.cls != NativeCan::kClassData) continue;
      writer_.put(m.begin, m.end, plugin::kItemData, m.value);
      last = m.end;
    }
    const bool miscounted = std::ranges::any_of(reading.marks, [](const CanMark& m) {
      return m.row == NativeCan::kRowErrors && m.cls == NativeCan::kClassStuffCountError;
    });
    const uint64_t acknowledged = shown(NativeCan::kClassAck) != nullptr ? 1 : 0;
    const CanMark* end = shown(NativeCan::kClassEnd);
    const uint32_t flags = end != nullptr && reading.checksumGood && !miscounted ? 0 : plugin::kItemDamaged;
    if (end != nullptr) {
      writer_.put(end->begin, end->end, plugin::kItemBoundary, acknowledged, flags);
    } else {
      writer_.put(last - 1, last, plugin::kItemBoundary, acknowledged, flags);
    }
  }

 private:
  plugin::StreamWriter writer_;
};

enum class Phase : uint8_t { awaitPause, idle, frame, heldLow };

class CanWalk {
 public:
  CanWalk(const CanTiming& timing, bool bits, bool invert, plugin::Annotations& out, const FrameOutput& frames)
      : timing_(timing),
        bits_(bits),
        invert_(invert),
        pause_(timing.slowBitsInSamples(kHalfBitsOfPause)),
        heldLow_(timing.slowBitsInSamples(kHalfBitsOfHeldLow)),
        longest_(timing.slowBitsInSamples(kMostHalfBitsOfFrame)),
        out_(out),
        frames_(frames) {
    edges_.reserve(kMostEdgesOfFrame + 1);
  }

  void start(bool level) {
    recessive_ = level != invert_;
    if (!recessive_) unreadFrom_ = 0;
  }

  void change(uint64_t at, bool level) {
    advance(at);
    recessive_ = level != invert_;
    lastEdge_ = at;
    switch (phase_) {
      case Phase::awaitPause:
        if (!recessive_ && !unreadFrom_) unreadFrom_ = at;
        break;
      case Phase::idle:
        phase_ = Phase::frame;
        begin(at);
        break;
      case Phase::frame:
        if (!recessive_ && (at - edges_.front() > longest_ || edges_.size() >= kMostEdgesOfFrame)) {
          close(at);
          phase_ = Phase::awaitPause;
          unreadFrom_ = at;
          break;
        }
        edges_.push_back(at);
        if (recessive_) closeAt_ = at + pause_;
        break;
      case Phase::heldLow:
        out_.emit(flagBegin_, at, NativeCan::kRowErrors, flagClass_, 0);
        phase_ = Phase::awaitPause;
        break;
    }
  }

  void finish(uint64_t samples) {
    advance(samples);
    if (phase_ == Phase::frame) {
      const CanReading reading = close(samples);
      if (reading.openFlagBegin) out_.emit(*reading.openFlagBegin, samples, NativeCan::kRowErrors, reading.openFlagClass, 0);
    } else if (phase_ == Phase::heldLow) {
      out_.emit(flagBegin_, samples, NativeCan::kRowErrors, flagClass_, 0);
    } else if (phase_ == Phase::awaitPause && unreadFrom_) {
      tellUnread(recessive_ ? lastEdge_ : samples);
    }
  }

  uint64_t progressAt(uint64_t position) {
    advance(position);
    if (phase_ == Phase::frame) return edges_.front();
    if (phase_ == Phase::heldLow) return flagBegin_;
    return unreadFrom_.value_or(UINT64_MAX);
  }

 private:
  void begin(uint64_t at) {
    edges_.clear();
    edges_.push_back(at);
  }

  void tellUnread(uint64_t end) {
    out_.emit(*unreadFrom_, end, NativeCan::kRowErrors, NativeCan::kClassNotDecoded, 0);
    unreadFrom_.reset();
  }

  void advance(uint64_t position) {
    if (phase_ == Phase::awaitPause) {
      if (!recessive_ || position - lastEdge_ < pause_) return;
      if (unreadFrom_) tellUnread(lastEdge_);
      phase_ = Phase::idle;
    } else if (phase_ == Phase::frame && recessive_) {
      while (phase_ == Phase::frame && position >= closeAt_) {
        const uint64_t needed = neededBehindFalseStarts(closeAt_);
        if (needed > closeAt_) {
          closeAt_ = needed;
          continue;
        }
        close(closeAt_);
        phase_ = Phase::idle;
      }
    } else if (phase_ == Phase::frame && position - lastEdge_ >= heldLow_) {
      const CanReading reading = close(lastEdge_ + heldLow_);
      flagBegin_ = reading.openFlagBegin.value_or(lastEdge_);
      flagClass_ = reading.openFlagBegin ? reading.openFlagClass : NativeCan::kClassErrorFrame;
      phase_ = Phase::heldLow;
    }
  }

  CanReading readFrom(std::span<const uint64_t> edges, uint64_t until) const {
    return readCanFrame(timing_, {.edges = edges, .samplesKnown = until, .previousFrameEnd = previousFrameEnd_, .bits = bits_});
  }

  uint64_t neededBehindFalseStarts(uint64_t until) const {
    std::span<const uint64_t> rest = edges_;
    CanReading reading = readFrom(rest, until);
    while (reading.edgesOfFalseStart != 0 && reading.edgesOfFalseStart < rest.size()) {
      rest = rest.subspan(reading.edgesOfFalseStart);
      reading = readFrom(rest, until);
    }
    return reading.needsSamplesUpTo;
  }

  CanReading close(uint64_t until) {
    std::span<const uint64_t> rest = edges_;
    CanReading reading;
    while (!rest.empty()) {
      reading = readFrom(rest, until);
      for (const CanMark& m : reading.marks) out_.emit(m.begin, m.end, m.row, m.cls, m.value);
      frames_.put(reading);
      if (reading.frameEnd != 0) previousFrameEnd_ = reading.frameEnd;
      if (reading.edgesOfFalseStart == 0) break;
      rest = rest.subspan(reading.edgesOfFalseStart);
    }
    return reading;
  }

  const CanTiming& timing_;
  bool bits_;
  bool invert_;
  uint64_t pause_;
  uint64_t heldLow_;
  uint64_t longest_;
  plugin::Annotations& out_;
  const FrameOutput& frames_;

  Phase phase_ = Phase::awaitPause;
  bool recessive_ = true;
  uint64_t lastEdge_ = 0;
  uint64_t closeAt_ = 0;
  std::vector<uint64_t> edges_;
  std::optional<uint64_t> unreadFrom_;
  uint64_t flagBegin_ = 0;
  uint32_t flagClass_ = 0;
  uint64_t previousFrameEnd_ = 0;
};

}

uint64_t NativeCan::lateSamples(const plugin::DecodeJob& job) const {
  return timingOf(job).slowBitsInSamples(kMostHalfBitsOfFrame + kHalfBitsOfHeldLow + kMostHalfBitsOfTail);
}

std::expected<void, std::string> NativeCan::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                   plugin::Annotations& out) {
  const auto line = job.channel("can_rx");
  if (!line) return std::unexpected("CAN needs CAN RX");
  const auto writer = out.output(job, "frames");
  if (!writer) return std::unexpected(writer.error());
  const FrameOutput frames(*writer);
  const CanTiming timing = timingOf(job);
  CanWalk can(timing, job.option("show_bits") == "yes", job.option("invert") == "yes", out, frames);
  auto progress = [&can](uint64_t position) { return can.progressAt(position); };
  input.onProgress(progress);
  const auto end = plugin::forEachChange(
      input, std::array<plugin::WatchedLine, 1>{{{*line, plugin::Edge::any}}}, std::array<uint32_t, 0>{},
      [&can](uint32_t levels) {
        can.start((levels & 1u) != 0);
        return true;
      },
      [&can](const auto& c) {
        can.change(c.at(), c.after(0));
        return true;
      });
  if (end) can.finish(*end);
  return {};
}

}
