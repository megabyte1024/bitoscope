/*
 * SPDX-License-Identifier: MIT
 */

#include "native_infrared.h"

#include <algorithm>
#include <array>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "infrared_frames.h"
#include "infrared_timing.h"
#include "numbers_as_text.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::ValueFormat;

namespace {

using bitoscope::display_text::formatFrequency;
using bitoscope::display_text::withThousands;

bool hasCarrier(const plugin::DecodeJob& job) { return job.option("input") == "carrier"; }

class InfraredLine {
 public:
  InfraredLine(const InfraredTiming& timing, plugin::Annotations& out, bool showBits)
      : timing_(timing), out_(out), frames_(timing, out, showBits) {}
  InfraredLine(const InfraredLine&) = delete;
  InfraredLine& operator=(const InfraredLine&) = delete;

  void beginMark(uint64_t at) {
    if (markSeen_ && at - markEnd_ <= timing_.longestSpaceInFrame) {
      showPulse(markEnd_, at, NativeInfrared::kClassSpace, lengthText(at - markEnd_));
    }
    frames_.beginMark(at);
    markBegin_ = at;
    inMark_ = true;
  }

  void endMark(uint64_t at, std::string_view carrier) {
    showPulse(markBegin_, at, NativeInfrared::kClassMark, std::format("{}{}", lengthText(at - markBegin_), carrier));
    frames_.endMark(at);
    markEnd_ = at;
    inMark_ = false;
    markSeen_ = true;
  }

  void skipCutMark(uint64_t end) { frames_.skipCutMark(end); }

  void advance(uint64_t position) { frames_.advance(position); }

  uint64_t oldestOpen(uint64_t position) const {
    const bool inSpace = !inMark_ && markSeen_ && position - markEnd_ <= timing_.longestSpaceInFrame;
    return (std::min)(frames_.oldestOpen(), inSpace ? markEnd_ : UINT64_MAX);
  }

 private:
  std::string lengthText(uint64_t samples) const {
    return std::format("{} us", withThousands((samples * 1'000'000 + timing_.rateHz / 2) / timing_.rateHz));
  }
  void showPulse(uint64_t begin, uint64_t end, uint32_t cls, std::string_view text) {
    out_.emitBytes(begin, end, NativeInfrared::kRowPulses, cls, std::vector<uint8_t>(text.begin(), text.end()));
  }

  const InfraredTiming timing_;
  plugin::Annotations& out_;
  InfraredFrames frames_;
  bool inMark_ = false;
  bool markSeen_ = false;
  uint64_t markBegin_ = 0;
  uint64_t markEnd_ = 0;
};

class ReceiverModule {
 public:
  ReceiverModule(InfraredLine& line, bool activeLevel) : line_(line), activeLevel_(activeLevel) {}

  void start(bool level) { markIsCut_ = level == activeLevel_; }

  void change(uint64_t at, bool level) {
    if (level == activeLevel_) {
      line_.beginMark(at);
    } else if (std::exchange(markIsCut_, false)) {
      line_.skipCutMark(at);
    } else {
      line_.endMark(at, "");
    }
  }

  uint64_t oldestOpenAt(uint64_t position) {
    if (!markIsCut_) line_.advance(position);
    return line_.oldestOpen(position);
  }

 private:
  InfraredLine& line_;
  const bool activeLevel_;
  bool markIsCut_ = false;
};

class CarrierBursts {
 public:
  CarrierBursts(InfraredLine& line, const InfraredTiming& timing) : line_(line), timing_(timing) {}

  void start([[maybe_unused]] bool level) {}

  void change(uint64_t at, [[maybe_unused]] bool level) {
    advance(at);
    if (edges_ == 0) {
      firstEdge_ = at;
      isCut_ = at <= timing_.longestPulseGap;
    } else if (edges_ == 1 && !isCut_) {
      line_.beginMark(firstEdge_);
    }
    if (edges_ % 2 == 0) lastPulse_ = at;
    lastEdge_ = at;
    ++edges_;
  }

  uint64_t oldestOpenAt(uint64_t position) {
    advance(position);
    return edges_ > 0 ? (std::min)(firstEdge_, line_.oldestOpen(firstEdge_)) : line_.oldestOpen(position);
  }

 private:
  void advance(uint64_t position) {
    const bool burstIsOpen = edges_ > 0 && position - lastEdge_ <= timing_.longestPulseGap;
    if (!burstIsOpen) {
      endBurst();
      line_.advance(position);
      return;
    }
    const bool markHasBegun = edges_ > 1 && !isCut_;
    line_.advance(markHasBegun ? lastEdge_ : firstEdge_);
  }

  void endBurst() {
    const uint64_t edges = std::exchange(edges_, 0);
    if (isCut_ && edges > 0) {
      line_.skipCutMark(lastEdge_);
    } else if (edges > 1) {
      line_.endMark(lastEdge_, carrierText((edges - 1) / 2));
    }
  }

  std::string carrierText(uint64_t periods) const {
    if (periods == 0) return "";
    const uint64_t samples = lastPulse_ - firstEdge_;
    const uint64_t tenthsOfKiloHz = (periods * timing_.rateHz + samples * 50) / (samples * 100);
    return std::format(", {}.{} kHz", tenthsOfKiloHz / 10, tenthsOfKiloHz % 10);
  }

  InfraredLine& line_;
  const InfraredTiming timing_;
  uint64_t edges_ = 0;
  uint64_t firstEdge_ = 0;
  uint64_t lastPulse_ = 0;
  uint64_t lastEdge_ = 0;
  bool isCut_ = false;
};

template <typename Source>
void readLine(plugin::DecodeInput& input, uint32_t channel, Source& source) {
  auto progress = [&source](uint64_t position) { return source.oldestOpenAt(position); };
  input.onProgress(progress);
  const auto end = plugin::forEachChange(
      input, std::array<plugin::WatchedLine, 1>{{{channel, plugin::Edge::any}}}, std::array<uint32_t, 0>{},
      [&source](uint32_t levels) {
        source.start((levels & 1u) != 0);
        return true;
      },
      [&source](const auto& c) {
        source.change(c.at(), c.after(0));
        return true;
      });
  if (end) (void)source.oldestOpenAt(*end);
}

}

DecoderDeclaration NativeInfrared::declaration() const {
  DecoderDeclaration d;
  d.name = "infrared";
  d.display = "Infrared remote control";
  d.version = "0.6.0";
  d.channels = {{.name = "line", .description = "output of receiver module or raw signal", .display = "Infrared"}};
  d.options = {{.name = "input",
                .description = "what line carries",
                .defaultValue = "receiver",
                .allowedValues = {{"receiver", "receiver module, active low"},
                                  {"receiver_inverted", "receiver module, active high"},
                                  {"carrier", "raw signal with carrier"}},
                .display = "Input"},
               {.name = "show_bits",
                .description = "one annotation per bit",
                .defaultValue = "yes",
                .allowedValues = {"yes", "no"},
                .display = "Show bits"}};
  const auto on = [](uint32_t row, uint32_t id, std::string_view name, AnnotationRole role,
                     ValueFormat format = ValueFormat::none, uint32_t digits = 0) {
    return plugin::AnnotationClass{
        .id = id, .name = std::string(name), .format = format, .hexDigits = digits, .role = role, .rows = {row}};
  };
  d.classes = {
      on(kRowKeys, kClassKey, "", AnnotationRole::data, ValueFormat::text),
      on(kRowKeys, kClassRepeat, "Repeat", AnnotationRole::info),
      on(kRowFields, kClassNec, "NEC", AnnotationRole::start),
      on(kRowFields, kClassSamsung, "Samsung", AnnotationRole::start),
      on(kRowFields, kClassRc5, "RC-5", AnnotationRole::start),
      on(kRowFields, kClassRc6, "RC-6", AnnotationRole::start),
      on(kRowFields, kClassSirc, "SIRC", AnnotationRole::start),
      on(kRowFields, kClassAddress, "Address", AnnotationRole::address, ValueFormat::hex, 2),
      on(kRowFields, kClassLongAddress, "16-bit address", AnnotationRole::address, ValueFormat::hex, 4),
      on(kRowFields, kClassCommand, "Command", AnnotationRole::control, ValueFormat::hex, 2),
      on(kRowFields, kClassInvertedCommand, "Inverted command", AnnotationRole::info, ValueFormat::hex, 2),
      on(kRowFields, kClassExtension, "Extension", AnnotationRole::address, ValueFormat::hex, 2),
      on(kRowFields, kClassToggle, "Toggle", AnnotationRole::info, ValueFormat::decimal),
      on(kRowFields, kClassMode, "Mode", AnnotationRole::info, ValueFormat::decimal),
      on(kRowBits, kClassBit, "", AnnotationRole::bit, ValueFormat::decimal),
      on(kRowPulses, kClassMark, "Mark", AnnotationRole::info, ValueFormat::text),
      on(kRowPulses, kClassSpace, "Space", AnnotationRole::none, ValueFormat::text),
      on(kRowErrors, kClassInvertedByteWrong, "Inverted byte does not fit", AnnotationRole::error),
      on(kRowErrors, kClassIncompleteFrame, "Incomplete frame", AnnotationRole::error, ValueFormat::nOfM),
      on(kRowErrors, kClassTooManyBits, "Too many bits", AnnotationRole::error),
      on(kRowErrors, kClassWrongPulse, "Wrong pulse", AnnotationRole::error),
      on(kRowErrors, kClassUnknownPulse, "Pulse fits no protocol", AnnotationRole::error),
  };
  d.rows = {{kRowPulses, "Pulses"}, {kRowBits, "Bits"}, {kRowFields, "Fields"}, {kRowKeys, "Keys"}, {kRowErrors, "Errors"}};
  return d;
}

std::expected<void, std::string> NativeInfrared::check(const plugin::DecodeJob& job) const {
  if (job.sampleRateMilliHz == 0) return std::unexpected("capture has no sample rate");
  const uint64_t neededHz = hasCarrier(job) ? InfraredTiming::kLowestCarrierRateHz : InfraredTiming::kLowestRateHz;
  if (job.sampleRateMilliHz >= neededHz * 1000) return {};
  return std::unexpected(std::format("sample rate {} is too low for infrared signal {}: at least {} is needed",
                                     formatFrequency(job.sampleRateMilliHz),
                                     hasCarrier(job) ? "with carrier" : "of receiver module",
                                     formatFrequency(neededHz * 1000)));
}

uint64_t NativeInfrared::lateSamples(const plugin::DecodeJob& job) const {
  const InfraredTiming timing(job.sampleRateMilliHz / 1000);
  return timing.late + (hasCarrier(job) ? timing.longestPulseGap : 0);
}

std::expected<void, std::string> NativeInfrared::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                        plugin::Annotations& out) {
  const auto channel = job.channel("line");
  if (!channel) return std::unexpected("infrared needs its line");
  const InfraredTiming timing(job.sampleRateMilliHz / 1000);
  InfraredLine line(timing, out, job.option("show_bits") == "yes");
  if (hasCarrier(job)) {
    CarrierBursts bursts(line, timing);
    readLine(input, *channel, bursts);
  } else {
    ReceiverModule module(line, job.option("input") == "receiver_inverted");
    readLine(input, *channel, module);
  }
  return {};
}

}
