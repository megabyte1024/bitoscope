/*
 * SPDX-License-Identifier: MIT
 */

#include "native_flexray.h"

#include <algorithm>
#include <array>
#include <format>
#include <memory>
#include <string_view>
#include <vector>

#include "flexray_line.h"
#include "numbers_as_text.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::ValueFormat;

namespace {

constexpr uint64_t kSamplesPerBit = 4;

struct BitRate {
  std::string_view option;
  std::string_view shown;
  uint64_t bitsPerSecond = 0;
};

constexpr std::array<BitRate, 3> kBitRates{{{"10000000", "10 Mbit/s", 10'000'000},
                                            {"5000000", "5 Mbit/s", 5'000'000},
                                            {"2500000", "2.5 Mbit/s", 2'500'000}}};

const BitRate* chosenBitRate(const plugin::DecodeJob& job) {
  const auto found = std::ranges::find(kBitRates, job.option("bit_rate"), &BitRate::option);
  return found == kBitRates.end() ? nullptr : &*found;
}

uint64_t leastSampleRate(uint64_t bitsPerSecond) { return kSamplesPerBit * bitsPerSecond * 1000; }

std::vector<FlexrayTiming> timingsOf(const plugin::DecodeJob& job) {
  std::vector<FlexrayTiming> timings;
  const BitRate* chosen = chosenBitRate(job);
  for (const BitRate& rate : kBitRates) {
    if (chosen != nullptr && chosen != &rate) continue;
    if (job.sampleRateMilliHz < leastSampleRate(rate.bitsPerSecond)) continue;
    timings.emplace_back(job.sampleRateMilliHz, rate.bitsPerSecond);
  }
  return timings;
}

FlexraySetup setupOf(const plugin::DecodeJob& job) {
  FlexraySetup setup{.showBits = job.option("show_bits") != "no"};
  if (job.option("channel") == "A") setup.channel = FlexrayChannel::a;
  if (job.option("channel") == "B") setup.channel = FlexrayChannel::b;
  return setup;
}

class FlexrayLines {
 public:
  FlexrayLines(const plugin::DecodeJob& job, plugin::Annotations& out, plugin::StreamWriter packets)
      : out_(out), packets_(packets) {
    const auto sink = [this](const FlexrayLine& from, const FlexrayReading& reading) { take(from, reading); };
    for (const FlexrayTiming& timing : timingsOf(job)) {
      lines_.push_back(std::make_unique<FlexrayLine>(timing, setupOf(job), sink));
    }
    if (chosenBitRate(job) != nullptr) locked_ = lines_.front().get();
  }
  FlexrayLines(const FlexrayLines&) = delete;
  FlexrayLines& operator=(const FlexrayLines&) = delete;

  template <class Do>
  void each(Do&& what) {
    for (const auto& line : lines_) {
      if (locked_ == nullptr || locked_ == line.get()) what(*line);
    }
  }

 private:
  void take(const FlexrayLine& from, const FlexrayReading& reading) {
    if (locked_ == nullptr && reading.provesBitRate) locked_ = &from;
    if (locked_ != &from) return;
    for (const FlexrayMark& m : reading.marks) {
      if (m.text.empty()) {
        out_.emit(m.begin, m.end, m.row, m.cls, m.value);
      } else {
        out_.emitBytes(m.begin, m.end, m.row, m.cls, {reinterpret_cast<const uint8_t*>(m.text.data()), m.text.size()});
      }
    }
    for (const plugin::StreamItem& item : reading.items) packets_.put(item);
  }

  plugin::Annotations& out_;
  plugin::StreamWriter packets_;
  std::vector<std::unique_ptr<FlexrayLine>> lines_{};
  const FlexrayLine* locked_ = nullptr;
};

}

DecoderDeclaration NativeFlexray::declaration() const {
  DecoderDeclaration d;
  d.name = "flexray";
  d.display = "FlexRay";
  d.version = "0.6.0";
  d.channels = {{.name = "line", .description = "RXD or TXD of transceiver, high when idle", .display = "Line"}};
  d.options = {{.name = "bit_rate",
                .description = "bits per second; auto: from first frame with right header CRC",
                .defaultValue = "auto",
                .allowedValues = {{"auto", "Auto"}},
                .display = "Bit rate"},
               {.name = "channel",
                .description = "channel of bus, decides initial value of frame CRC",
                .defaultValue = "auto",
                .allowedValues = {{"auto", "Auto"}, {"A", "A"}, {"B", "B"}},
                .display = "Channel"},
               {.name = "show_bits",
                .description = "show every bit",
                .defaultValue = "yes",
                .allowedValues = {"yes", "no"},
                .display = "Show bits"}};
  for (const BitRate& rate : kBitRates) {
    d.options.front().allowedValues.push_back({std::string(rate.option), std::string(rate.shown)});
  }
  const auto add = [&d](uint32_t id, std::string_view name, AnnotationRole role, uint32_t row,
                        ValueFormat format = ValueFormat::none, uint32_t digits = 0) {
    d.classes.push_back({.id = id, .name = std::string(name), .format = format, .hexDigits = digits, .role = role, .rows = {row}});
  };
  const auto field = [&add](uint32_t id, std::string_view name, AnnotationRole role,
                            ValueFormat format = ValueFormat::none, uint32_t digits = 0) {
    add(id, name, role, kRowFields, format, digits);
  };
  const auto fault = [&add](uint32_t id, std::string_view name) { add(id, name, AnnotationRole::error, kRowErrors); };
  add(kClassBit, "", AnnotationRole::bit, kRowBits, ValueFormat::decimal);
  field(kClassTss, "TSS", AnnotationRole::start);
  field(kClassFrameStart, "Frame start", AnnotationRole::start);
  field(kClassReservedBit, "Reserved bit", AnnotationRole::info);
  field(kClassPreamble, "Payload preamble", AnnotationRole::control);
  field(kClassNmVectorPresent, "NM vector in payload", AnnotationRole::control);
  field(kClassMessageIdPresent, "Message ID in payload", AnnotationRole::control);
  field(kClassNullIndicator, "Null frame indicator", AnnotationRole::control);
  field(kClassSyncIndicator, "Sync frame indicator", AnnotationRole::control);
  field(kClassStartupIndicator, "Startup frame indicator", AnnotationRole::control);
  field(kClassFrameId, "Frame ID", AnnotationRole::address, ValueFormat::decimal);
  field(kClassPayloadLength, "Payload length", AnnotationRole::control, ValueFormat::decimal);
  field(kClassHeaderCrc, "Header CRC", AnnotationRole::info, ValueFormat::hex, 3);
  field(kClassCycle, "Cycle", AnnotationRole::control, ValueFormat::decimal);
  field(kClassMessageId, "Message ID", AnnotationRole::address, ValueFormat::hex, 4);
  field(kClassData, "Data", AnnotationRole::data, ValueFormat::hex, 2);
  field(kClassFrameCrcA, "Frame CRC of channel A", AnnotationRole::ok, ValueFormat::hex, 6);
  field(kClassFrameCrcB, "Frame CRC of channel B", AnnotationRole::ok, ValueFormat::hex, 6);
  field(kClassFrameCrc, "Frame CRC", AnnotationRole::info, ValueFormat::hex, 6);
  field(kClassFrameEnd, "Frame end", AnnotationRole::stop);
  field(kClassDts, "DTS", AnnotationRole::stop);
  add(kClassFrame, "Frame", AnnotationRole::data, kRowFrames, ValueFormat::text);
  add(kClassNullFrame, "Null frame", AnnotationRole::info, kRowFrames, ValueFormat::text);
  add(kClassSyncFrame, "Sync frame", AnnotationRole::data, kRowFrames, ValueFormat::text);
  add(kClassStartupFrame, "Startup frame", AnnotationRole::data, kRowFrames, ValueFormat::text);
  add(kClassCasOrMts, "CAS or MTS", AnnotationRole::control, kRowSymbols);
  add(kClassWakeupSymbol, "Wakeup symbol", AnnotationRole::control, kRowSymbols);
  fault(kClassWrongFrameStart, "Wrong frame start");
  fault(kClassWrongByteStart, "Wrong byte start");
  fault(kClassWrongHeaderCrc, "Wrong header CRC");
  fault(kClassWrongFrameCrc, "Wrong frame CRC");
  fault(kClassWrongFrameEnd, "Wrong frame end");
  fault(kClassFrameCut, "Frame cut");
  fault(kClassLineLow, "Line low");
  d.rows = {{kRowBits, "Bits"},
            {kRowFields, "Fields"},
            {kRowFrames, "Frames"},
            {kRowSymbols, "Symbols"},
            {kRowErrors, "Errors"}};
  d.outputs = {{.name = "packets",
                .description = "payload of each frame, value at begin is frame ID",
                .type = plugin::StreamType::packets,
                .width = 8,
                .display = "Packets",
                .carries = "flexray"}};
  return d;
}

std::expected<void, std::string> NativeFlexray::check(const plugin::DecodeJob& job) const {
  if (job.sampleRateMilliHz == 0) return std::unexpected("capture has no sample rate");
  const BitRate* chosen = chosenBitRate(job);
  const BitRate& slowest = chosen != nullptr ? *chosen : kBitRates.back();
  const uint64_t least = leastSampleRate(slowest.bitsPerSecond);
  if (job.sampleRateMilliHz < least) {
    return std::unexpected(std::format("sample rate {} is too low for FlexRay at {}: at least {} is needed",
                                       display_text::formatFrequency(job.sampleRateMilliHz), slowest.shown,
                                       display_text::formatFrequency(least)));
  }
  return {};
}

uint64_t NativeFlexray::lateSamples(const plugin::DecodeJob& job) const {
  const std::vector<FlexrayTiming> timings = timingsOf(job);
  return timings.empty() ? 0 : timings.back().lateSamples();
}

std::expected<void, std::string> NativeFlexray::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                       plugin::Annotations& out) {
  const auto line = job.channel("line");
  if (!line) return std::unexpected("FlexRay needs its line");
  const auto packets = out.output(job, "packets");
  if (!packets) return std::unexpected(packets.error());

  FlexrayLines lines(job, out, *packets);
  auto progress = [&lines](uint64_t position) {
    uint64_t oldest = position;
    lines.each([&oldest, position](FlexrayLine& l) { oldest = (std::min)(oldest, l.oldestOpenAt(position)); });
    return oldest;
  };
  input.onProgress(progress);
  const auto end = plugin::forEachChange(
      input, std::array<plugin::WatchedLine, 1>{{{*line, plugin::Edge::any}}}, std::array<uint32_t, 0>{},
      [&lines](uint32_t levels) {
        lines.each([levels](FlexrayLine& l) { l.start((levels & 1u) != 0); });
        return true;
      },
      [&lines](const auto& c) {
        lines.each([&c](FlexrayLine& l) { l.edge(c.at(), c.after(0)); });
        return true;
      });
  if (end) lines.each([&end](FlexrayLine& l) { l.finish(*end); });
  return {};
}

}
