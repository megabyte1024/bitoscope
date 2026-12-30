/*
 * SPDX-License-Identifier: MIT
 */

#include "native_tpiu.h"

#include <algorithm>
#include <array>
#include <bit>
#include <format>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "itm_packets.h"
#include "tpiu_stream.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::OptionType;
using plugin::ValueFormat;

namespace {

struct NamedException {
  uint32_t number;
  std::string_view name;
};

constexpr std::array<NamedException, 10> kNamedExceptions{{{2, "NMI"},
                                                           {3, "HardFault"},
                                                           {4, "MemManage"},
                                                           {5, "BusFault"},
                                                           {6, "UsageFault"},
                                                           {7, "SecureFault"},
                                                           {11, "SVCall"},
                                                           {12, "DebugMonitor"},
                                                           {14, "PendSV"},
                                                           {15, "SysTick"}}};
constexpr uint32_t kFirstInterrupt = 16;
constexpr uint64_t kSilencesPerSecond = 5;

}

DecoderDeclaration NativeTpiu::declaration() const {
  DecoderDeclaration d;
  d.name = "tpiu";
  d.display = "TPIU";
  d.version = "0.6.0";
  d.channels = {{.name = "clk", .description = "trace clock (TRACECLK)", .display = "CLK"},
                {.name = "d0", .description = "trace data 0 (TRACEDATA0)", .display = "D0"},
                {.name = "d1",
                 .description = "trace data 1, for 2 and 4 data lines",
                 .optional = true,
                 .display = "D1"},
                {.name = "d2", .description = "trace data 2, for 4 data lines", .optional = true, .display = "D2"},
                {.name = "d3", .description = "trace data 3, for 4 data lines", .optional = true, .display = "D3"}};
  d.options = {{.name = "source",
                .description = "number of ITM in trace stream",
                .type = OptionType::integer,
                .defaultValue = "1",
                .min = 1,
                .max = 111,
                .display = "Trace source"},
               {.name = "log_port",
                .description = "ITM port with log text",
                .type = OptionType::integer,
                .defaultValue = "0",
                .min = 0,
                .max = kPorts - 1,
                .display = "Log port"},
               {.name = "show_bytes",
                .description = "one annotation per byte of trace stream",
                .defaultValue = "no",
                .allowedValues = {"yes", "no"},
                .display = "Show trace bytes"}};
  d.classes = {
      {.id = kClassLog, .format = ValueFormat::hex, .hexDigits = 2, .role = AnnotationRole::data, .rows = {kRowLog}},
      {.id = kClassLine, .format = ValueFormat::text, .role = AnnotationRole::info, .rows = {kRowLines}},
      {.id = kClassOverflow, .name = "Overflow", .role = AnnotationRole::error, .rows = {kRowErrors}},
      {.id = kClassUnknownPacket,
       .name = "Unknown packet",
       .format = ValueFormat::hex,
       .hexDigits = 2,
       .role = AnnotationRole::error,
       .rows = {kRowErrors}},
      {.id = kClassNoSync, .name = "No sync", .role = AnnotationRole::info, .rows = {kRowErrors}},
      {.id = kClassSyncLost, .name = "Sync lost", .role = AnnotationRole::error, .rows = {kRowErrors}},
      {.id = kClassIncompleteFrame,
       .name = "Incomplete frame",
       .format = ValueFormat::nOfMBytes,
       .role = AnnotationRole::info,
       .rows = {kRowErrors}},
      {.id = kClassTimestamp,
       .name = "Timestamp",
       .format = ValueFormat::decimal,
       .role = AnnotationRole::info,
       .rows = {kRowTime}},
      {.id = kClassGlobalTimeLow,
       .name = "Global time low",
       .format = ValueFormat::hex,
       .hexDigits = 7,
       .role = AnnotationRole::info,
       .rows = {kRowTime}},
      {.id = kClassGlobalTimeHigh,
       .name = "Global time high",
       .format = ValueFormat::hex,
       .role = AnnotationRole::info,
       .rows = {kRowTime}},
      {.id = kClassExceptionEntered,
       .name = "Exception entered",
       .format = ValueFormat::decimal,
       .role = AnnotationRole::start,
       .rows = {kRowEvents}},
      {.id = kClassExceptionLeft,
       .name = "Exception left",
       .format = ValueFormat::decimal,
       .role = AnnotationRole::stop,
       .rows = {kRowEvents}},
      {.id = kClassExceptionResumed,
       .name = "Exception resumed",
       .format = ValueFormat::decimal,
       .role = AnnotationRole::control,
       .rows = {kRowEvents}},
      {.id = kClassProgramCounter,
       .name = "Program counter",
       .format = ValueFormat::hex,
       .hexDigits = 8,
       .role = AnnotationRole::address,
       .rows = {kRowEvents}},
      {.id = kClassProgramCounterHidden,
       .name = "Program counter hidden",
       .role = AnnotationRole::info,
       .rows = {kRowEvents}},
      {.id = kClassLateTimestamp,
       .name = "Late timestamp",
       .format = ValueFormat::decimal,
       .role = AnnotationRole::info,
       .rows = {kRowTime}},
      {.id = kClassInterruptEntered,
       .name = "Interrupt entered",
       .format = ValueFormat::decimal,
       .role = AnnotationRole::start,
       .rows = {kRowEvents}},
      {.id = kClassInterruptLeft,
       .name = "Interrupt left",
       .format = ValueFormat::decimal,
       .role = AnnotationRole::stop,
       .rows = {kRowEvents}},
      {.id = kClassInterruptResumed,
       .name = "Interrupt resumed",
       .format = ValueFormat::decimal,
       .role = AnnotationRole::control,
       .rows = {kRowEvents}},
      {.id = kClassMainProgramResumed,
       .name = "Main program resumed",
       .role = AnnotationRole::control,
       .rows = {kRowEvents}},
      {.id = kClassAsleep, .name = "CPU asleep", .role = AnnotationRole::info, .rows = {kRowEvents}},
      {.id = kClassCounters,
       .name = "Counter overflow",
       .format = ValueFormat::hex,
       .hexDigits = 2,
       .role = AnnotationRole::info,
       .rows = {kRowEvents}},
      {.id = kClassByte,
       .name = "Byte",
       .format = ValueFormat::hex,
       .hexDigits = 2,
       .role = AnnotationRole::data,
       .rows = {kRowBytes}},
      {.id = kClassOtherByte,
       .name = "Other source",
       .format = ValueFormat::hex,
       .hexDigits = 2,
       .role = AnnotationRole::info,
       .rows = {kRowBytes}},
  };
  for (const NamedException& exception : kNamedExceptions) {
    const uint32_t first = exceptionClass(exception.number);
    d.classes.push_back({.id = first,
                         .name = std::format("{} entered", exception.name),
                         .role = AnnotationRole::start,
                         .rows = {kRowEvents}});
    d.classes.push_back({.id = first + 1,
                         .name = std::format("{} left", exception.name),
                         .role = AnnotationRole::stop,
                         .rows = {kRowEvents}});
    d.classes.push_back({.id = first + 2,
                         .name = std::format("{} resumed", exception.name),
                         .role = AnnotationRole::control,
                         .rows = {kRowEvents}});
  }
  for (uint32_t c = 0; c < kComparators; ++c) {
    const uint32_t first = kFirstWatchClass + c * kWatchClassesPerComparator;
    d.classes.push_back({.id = first,
                         .name = std::format("Watch {} program counter", c),
                         .format = ValueFormat::hex,
                         .hexDigits = 8,
                         .role = AnnotationRole::address,
                         .rows = {kRowEvents}});
    d.classes.push_back({.id = first + 1,
                         .name = std::format("Watch {} address", c),
                         .format = ValueFormat::hex,
                         .hexDigits = 4,
                         .role = AnnotationRole::address,
                         .rows = {kRowEvents}});
    d.classes.push_back({.id = first + 2,
                         .name = std::format("Watch {} read", c),
                         .format = ValueFormat::hex,
                         .hexDigits = 2,
                         .role = AnnotationRole::data,
                         .rows = {kRowEvents}});
    d.classes.push_back({.id = first + 3,
                         .name = std::format("Watch {} write", c),
                         .format = ValueFormat::hex,
                         .hexDigits = 2,
                         .role = AnnotationRole::data,
                         .rows = {kRowEvents}});
    d.classes.push_back({.id = first + 4,
                         .name = std::format("Watch {} match", c),
                         .role = AnnotationRole::info,
                         .rows = {kRowEvents}});
  }
  for (uint32_t port = 0; port < kPorts; ++port) {
    d.classes.push_back({.id = kFirstPortClass + port,
                         .name = std::format("Port {}", port),
                         .format = ValueFormat::hex,
                         .hexDigits = 2,
                         .role = AnnotationRole::data,
                         .rows = {kRowPorts}});
  }
  d.rows = {{kRowLines, "Lines"}, {kRowLog, "Log"},   {kRowPorts, "Other ports"}, {kRowEvents, "Events"},
            {kRowTime, "Time"},   {kRowErrors, "Errors"}, {kRowBytes, "Trace bytes"}};
  d.toldLateRows = {kRowLines, kRowLog, kRowPorts, kRowEvents, kRowTime, kRowErrors, kRowBytes};
  d.outputs = {{.name = "bytes", .description = "bytes of chosen trace source", .width = 8, .display = "Bytes"}};
  return d;
}

std::expected<void, std::string> NativeTpiu::check(const plugin::DecodeJob& job) const {
  const bool d1 = job.channel("d1").has_value();
  const bool d2 = job.channel("d2").has_value();
  const bool d3 = job.channel("d3").has_value();
  if (d2 != d3 || (d2 && !d1)) {
    return std::unexpected("TPIU has 1, 2 or 4 data lines: D0, D0 and D1, or D0 to D3");
  }
  return {};
}

namespace {

using Trace = NativeTpiu;

struct Settings {
  uint32_t source = 1;
  uint32_t logPort = 0;
  bool showBytes = false;
  uint64_t samplesOfSilence = UINT64_MAX / 2;
};

class LogLines {
 public:
  LogLines(plugin::Annotations& out, uint64_t samplesOfSilence) : out_(out), samplesOfSilence_(samplesOfSilence) {}

  void add(std::span<const TraceByte> written) {
    for (const TraceByte& character : written) {
      const bool fillsWiderWrite = character.value == 0 && written.size() > 1;
      if (!fillsWiderWrite) add(character);
    }
  }

  void noCharacterBefore(uint64_t sample) {
    if (sample >= closesAt_) show();
  }

  void show() {
    if (text_.empty()) return;
    out_.emitBytes(begin_, end_, Trace::kRowLines, Trace::kClassLine, text_);
    text_.clear();
    closesAt_ = UINT64_MAX;
  }

  uint64_t oldestOpen() const { return text_.empty() ? UINT64_MAX : begin_; }

 private:
  static constexpr size_t kLongestLine = 256;

  void add(const TraceByte& character) {
    noCharacterBefore(character.begin);
    if (character.value == '\n' || character.value == '\r' || character.value == 0) {
      show();
      return;
    }
    const bool insideUtf8Character = (character.value & 0xC0) == 0x80;
    const size_t roomNeeded = insideUtf8Character ? 1 : utf8Length(character.value);
    if (text_.size() + roomNeeded > kLongestLine) show();
    if (text_.empty()) begin_ = character.begin;
    text_.push_back(character.value);
    end_ = character.end;
    closesAt_ = end_ + samplesOfSilence_;
  }

  static size_t utf8Length(uint8_t lead) {
    if (lead >= 0xF0) return 4;
    if (lead >= 0xE0) return 3;
    return lead >= 0xC0 ? 2 : 1;
  }

  plugin::Annotations& out_;
  uint64_t samplesOfSilence_;
  uint64_t closesAt_ = UINT64_MAX;
  std::vector<uint8_t> text_;
  uint64_t begin_ = 0;
  uint64_t end_ = 0;
};

class PacketSense {
 public:
  void note(const ItmPacket& packet) {
    const bool unknown = packet.kind == ItmKind::unknown;
    const bool sameUnknownKindAgain = unknown && packet.value == lastUnknownHeader_;
    if (unknown) lastUnknownHeader_ = packet.value;
    lastPackets_ = (lastPackets_ << 1) | (unknown && !sameUnknownKindAgain ? 1u : 0u);
    if (packets_ < kPacketsJudged) ++packets_;
    const int senseless = std::popcount(lastPackets_);
    if (packets_ == kPacketsJudged && senseless <= kSenselessInGoodStream) wasGood_ = true;
    if (wasGood_ && senseless >= kSenselessInLostStream) lost_ = true;
  }

  bool lost() const { return lost_; }

  void restart() { *this = PacketSense(); }

 private:
  static constexpr int kPacketsJudged = 64;
  static constexpr int kSenselessInGoodStream = 3;
  static constexpr int kSenselessInLostStream = 12;

  uint64_t lastPackets_ = 0;
  uint64_t lastUnknownHeader_ = UINT64_MAX;
  int packets_ = 0;
  bool wasGood_ = false;
  bool lost_ = false;
};

class TraceJob final : public TpiuSink, public ItmSink {
 public:
  TraceJob(plugin::Annotations& out, plugin::StreamWriter bytes, uint32_t dataLines, const Settings& settings)
      : out_(out),
        bytes_(bytes),
        settings_(settings),
        tpiu_(dataLines, *this, settings.source),
        itm_(*this),
        lines_(out, settings.samplesOfSilence) {}

  void clockEdge(uint64_t at, uint32_t levels) {
    edges_[edgeCount_++] = {at, levels};
    if (edgeCount_ == edges_.size()) readEdges();
  }

  uint64_t oldestOpen(uint64_t reached) {
    readEdges();
    closeSilentLine(reached);
    return (std::min)({unsyncedFrom_.value_or(tpiu_.oldestOpen()), itm_.oldestOpen(), lines_.oldestOpen()});
  }

  void finish(uint64_t end) {
    readEdges();
    itm_.finish();
    lines_.show();
    if (unsyncedFrom_ && *unsyncedFrom_ < end) showUnsynced(end);
    if (const auto open = tpiu_.openFrame()) {
      out_.emit(open->begin, open->end, Trace::kRowErrors, Trace::kClassIncompleteFrame,
                open->bytes | (uint64_t{TpiuStream::kFrameBytes} << 32));
    }
  }

  void syncFound(uint64_t syncEnd) override {
    showUnsynced(syncEnd);
    unsyncedFrom_.reset();
    everSynced_ = true;
  }

  void syncLost(uint64_t firstUnreadSample) override {
    unsyncedFrom_ = firstUnreadSample;
    itm_.finish();
    itm_.restart();
    sense_.restart();
    lines_.show();
  }

  void sourceByte(uint32_t source, const TraceByte& byte) override {
    const bool chosen = source == settings_.source;
    if (settings_.showBytes) {
      out_.emit(byte.begin, byte.end, Trace::kRowBytes, chosen ? Trace::kClassByte : Trace::kClassOtherByte,
                byte.value);
    }
    if (!chosen) return;
    bytes_.put(byte.begin, byte.end, plugin::kItemData, byte.value);
    itm_.byte(byte);
  }

  void pause() override { itm_.pause(); }

  bool bytesMakeSense() const override { return !sense_.lost(); }

  void packet(const ItmPacket& packet) override {
    sense_.note(packet);
    if (packet.kind == ItmKind::stimulus && packet.portOrComparator == settings_.logPort) {
      for (const TraceByte& byte : packet.payload) {
        out_.emit(byte.begin, byte.end, Trace::kRowLog, Trace::kClassLog, byte.value);
      }
      lines_.add(packet.payload);
      return;
    }
    if (packet.kind == ItmKind::overflow || packet.kind == ItmKind::unknown) lines_.show();
    const Place place = placeOf(packet);
    out_.emit(packet.begin, packet.end, place.row, place.cls, place.value.value_or(packet.value));
  }

 private:
  void readEdges() {
    if (edgeCount_ == 0) return;
    const uint64_t last = edges_[edgeCount_ - 1].at;
    tpiu_.clockEdges(std::span(edges_).first(edgeCount_));
    edgeCount_ = 0;
    closeSilentLine(last);
  }

  void closeSilentLine(uint64_t reached) {
    lines_.noCharacterBefore((std::min)({reached, tpiu_.oldestOpen(), itm_.oldestOpen()}));
  }

  struct Place {
    uint32_t row = 0;
    uint32_t cls = 0;
    std::optional<uint64_t> value{};
  };

  enum class ExceptionStep : uint32_t { entered = 0, left = 1, resumed = 2 };

  static Place placeOfException(uint64_t number, ExceptionStep step) {
    const uint32_t offset = static_cast<uint32_t>(step);
    if (number >= kFirstInterrupt) {
      return {Trace::kRowEvents, Trace::kClassInterruptEntered + offset, number - kFirstInterrupt};
    }
    if (number == 0 && step == ExceptionStep::resumed) return {Trace::kRowEvents, Trace::kClassMainProgramResumed, 0};
    if (std::ranges::contains(kNamedExceptions, number, &NamedException::number)) {
      return {Trace::kRowEvents, Trace::exceptionClass(static_cast<uint32_t>(number)) + offset, 0};
    }
    return {Trace::kRowEvents, Trace::kClassExceptionEntered + offset, number};
  }

  static Place placeOf(const ItmPacket& packet) {
    const uint32_t watch =
        Trace::kFirstWatchClass + packet.portOrComparator * Trace::kWatchClassesPerComparator;
    switch (packet.kind) {
      case ItmKind::stimulus: return {Trace::kRowPorts, Trace::kFirstPortClass + packet.portOrComparator};
      case ItmKind::overflow: return {Trace::kRowErrors, Trace::kClassOverflow};
      case ItmKind::localTime: return {Trace::kRowTime, Trace::kClassTimestamp};
      case ItmKind::localTimeLate: return {Trace::kRowTime, Trace::kClassLateTimestamp};
      case ItmKind::globalTimeLow: return {Trace::kRowTime, Trace::kClassGlobalTimeLow};
      case ItmKind::globalTimeHigh: return {Trace::kRowTime, Trace::kClassGlobalTimeHigh};
      case ItmKind::counters: return {Trace::kRowEvents, Trace::kClassCounters};
      case ItmKind::exceptionEntered: return placeOfException(packet.value, ExceptionStep::entered);
      case ItmKind::exceptionLeft: return placeOfException(packet.value, ExceptionStep::left);
      case ItmKind::exceptionResumed: return placeOfException(packet.value, ExceptionStep::resumed);
      case ItmKind::programCounter: return {Trace::kRowEvents, Trace::kClassProgramCounter};
      case ItmKind::programCounterHidden: return {Trace::kRowEvents, Trace::kClassProgramCounterHidden};
      case ItmKind::asleep: return {Trace::kRowEvents, Trace::kClassAsleep};
      case ItmKind::watchProgramCounter: return {Trace::kRowEvents, watch};
      case ItmKind::watchAddress: return {Trace::kRowEvents, watch + 1};
      case ItmKind::watchRead: return {Trace::kRowEvents, watch + 2};
      case ItmKind::watchWrite: return {Trace::kRowEvents, watch + 3};
      case ItmKind::watchMatch: return {Trace::kRowEvents, watch + 4};
      case ItmKind::unknown: break;
    }
    return {Trace::kRowErrors, Trace::kClassUnknownPacket};
  }

  void showUnsynced(uint64_t end) {
    if (!unsyncedFrom_ || *unsyncedFrom_ >= end) return;
    out_.emit(*unsyncedFrom_, end, Trace::kRowErrors, everSynced_ ? Trace::kClassSyncLost : Trace::kClassNoSync, 0);
  }

  plugin::Annotations& out_;
  plugin::StreamWriter bytes_;
  Settings settings_;
  TpiuStream tpiu_;
  ItmPackets itm_;
  LogLines lines_;
  PacketSense sense_;
  std::array<ClockedLevels, 256> edges_{};
  size_t edgeCount_ = 0;
  std::optional<uint64_t> unsyncedFrom_ = 0;
  bool everSynced_ = false;
};

template <size_t DataLines>
std::optional<uint64_t> readLines(plugin::DecodeInput& input, uint32_t clock,
                                  const std::array<uint32_t, DataLines>& data, TraceJob& trace) {
  const std::array<plugin::WatchedLine, 1> lines{{{clock, plugin::Edge::any}}};
  return plugin::forEachChange(
      input, lines, data, [](uint32_t) { return true; },
      [&trace](const auto& c) {
        uint32_t levels = 0;
        for (size_t d = 0; d < DataLines; ++d) levels |= (c.sampled(d) ? 1u : 0u) << d;
        trace.clockEdge(c.at(), levels);
        return true;
      });
}

}

std::expected<void, std::string> NativeTpiu::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                             plugin::Annotations& out) {
  const auto clock = job.channel("clk");
  const auto d0 = job.channel("d0");
  if (!clock || !d0) return std::unexpected("TPIU needs CLK and D0 channels");
  const auto d1 = job.channel("d1");
  const auto d2 = job.channel("d2");
  const auto d3 = job.channel("d3");
  const auto bytes = out.output(job, "bytes");
  if (!bytes) return std::unexpected(bytes.error());
  const Settings settings{.source = static_cast<uint32_t>(job.optionInt("source").value_or(1)),
                          .logPort = static_cast<uint32_t>(job.optionInt("log_port").value_or(0)),
                          .showBytes = job.option("show_bytes") == "yes",
                          .samplesOfSilence = job.sampleRateMilliHz / (1000 * kSilencesPerSecond) + 1};
  const uint32_t dataLines = d3 ? 4 : d1 ? 2 : 1;
  TraceJob trace(out, *bytes, dataLines, settings);
  auto oldestOpen = [&trace](uint64_t reached) { return trace.oldestOpen(reached); };
  input.onProgress(oldestOpen);

  std::optional<uint64_t> end;
  if (d1 && d2 && d3) {
    end = readLines<4>(input, *clock, {*d0, *d1, *d2, *d3}, trace);
  } else if (d1) {
    end = readLines<2>(input, *clock, {*d0, *d1}, trace);
  } else {
    end = readLines<1>(input, *clock, {*d0}, trace);
  }
  if (end) trace.finish(*end);
  return {};
}

}
