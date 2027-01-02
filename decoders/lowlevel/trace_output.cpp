/*
 * SPDX-License-Identifier: MIT
 */

#include "trace_output.h"

#include <algorithm>
#include <array>
#include <bit>
#include <format>
#include <optional>
#include <string_view>

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::OptionType;
using plugin::ValueFormat;

namespace {

using Trace = TraceIds;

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

size_t utf8Length(uint8_t lead) {
  if (lead >= 0xF0) return 4;
  if (lead >= 0xE0) return 3;
  return lead >= 0xC0 ? 2 : 1;
}

struct Place {
  uint32_t row = 0;
  uint32_t cls = 0;
  std::optional<uint64_t> value{};
};

enum class ExceptionStep : uint32_t { entered = 0, left = 1, resumed = 2 };

Place placeOfException(uint64_t number, ExceptionStep step) {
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

Place placeOf(const ItmPacket& packet) {
  const uint32_t watch = Trace::kFirstWatchClass + packet.portOrComparator * Trace::kWatchClassesPerComparator;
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

}

TraceSettings traceSettingsOf(const plugin::DecodeJob& job) {
  return {.logPort = static_cast<uint32_t>(job.optionInt("log_port").value_or(0)),
          .showBytes = job.option("show_bytes") == "yes",
          .samplesOfSilence = job.sampleRateMilliHz / (1000 * kSilencesPerSecond) + 1};
}

std::vector<plugin::DecoderOption> traceOptions() {
  return {{.name = "source",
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
           .max = Trace::kPorts - 1,
           .display = "Log port"},
          {.name = "show_bytes",
           .description = "one annotation per byte of trace stream",
           .defaultValue = "no",
           .allowedValues = {"yes", "no"},
           .display = "Show trace bytes"}};
}

void declareTraceRows(DecoderDeclaration& d) {
  d.classes = {
      {.id = Trace::kClassLog,
       .format = ValueFormat::hex,
       .hexDigits = 2,
       .role = AnnotationRole::data,
       .rows = {Trace::kRowLog}},
      {.id = Trace::kClassLine, .format = ValueFormat::text, .role = AnnotationRole::info, .rows = {Trace::kRowLines}},
      {.id = Trace::kClassOverflow, .name = "Overflow", .role = AnnotationRole::error, .rows = {Trace::kRowErrors}},
      {.id = Trace::kClassUnknownPacket,
       .name = "Unknown packet",
       .format = ValueFormat::hex,
       .hexDigits = 2,
       .role = AnnotationRole::error,
       .rows = {Trace::kRowErrors}},
      {.id = Trace::kClassNoSync, .name = "No sync", .role = AnnotationRole::info, .rows = {Trace::kRowErrors}},
      {.id = Trace::kClassSyncLost, .name = "Sync lost", .role = AnnotationRole::error, .rows = {Trace::kRowErrors}},
      {.id = Trace::kClassIncompleteFrame,
       .name = "Incomplete frame",
       .format = ValueFormat::nOfMBytes,
       .role = AnnotationRole::info,
       .rows = {Trace::kRowErrors}},
      {.id = Trace::kClassTimestamp,
       .name = "Timestamp",
       .format = ValueFormat::decimal,
       .role = AnnotationRole::info,
       .rows = {Trace::kRowTime}},
      {.id = Trace::kClassGlobalTimeLow,
       .name = "Global time low",
       .format = ValueFormat::hex,
       .hexDigits = 7,
       .role = AnnotationRole::info,
       .rows = {Trace::kRowTime}},
      {.id = Trace::kClassGlobalTimeHigh,
       .name = "Global time high",
       .format = ValueFormat::hex,
       .role = AnnotationRole::info,
       .rows = {Trace::kRowTime}},
      {.id = Trace::kClassExceptionEntered,
       .name = "Exception entered",
       .format = ValueFormat::decimal,
       .role = AnnotationRole::start,
       .rows = {Trace::kRowEvents}},
      {.id = Trace::kClassExceptionLeft,
       .name = "Exception left",
       .format = ValueFormat::decimal,
       .role = AnnotationRole::stop,
       .rows = {Trace::kRowEvents}},
      {.id = Trace::kClassExceptionResumed,
       .name = "Exception resumed",
       .format = ValueFormat::decimal,
       .role = AnnotationRole::control,
       .rows = {Trace::kRowEvents}},
      {.id = Trace::kClassProgramCounter,
       .name = "Program counter",
       .format = ValueFormat::hex,
       .hexDigits = 8,
       .role = AnnotationRole::address,
       .rows = {Trace::kRowEvents}},
      {.id = Trace::kClassProgramCounterHidden,
       .name = "Program counter hidden",
       .role = AnnotationRole::info,
       .rows = {Trace::kRowEvents}},
      {.id = Trace::kClassLateTimestamp,
       .name = "Late timestamp",
       .format = ValueFormat::decimal,
       .role = AnnotationRole::info,
       .rows = {Trace::kRowTime}},
      {.id = Trace::kClassInterruptEntered,
       .name = "Interrupt entered",
       .format = ValueFormat::decimal,
       .role = AnnotationRole::start,
       .rows = {Trace::kRowEvents}},
      {.id = Trace::kClassInterruptLeft,
       .name = "Interrupt left",
       .format = ValueFormat::decimal,
       .role = AnnotationRole::stop,
       .rows = {Trace::kRowEvents}},
      {.id = Trace::kClassInterruptResumed,
       .name = "Interrupt resumed",
       .format = ValueFormat::decimal,
       .role = AnnotationRole::control,
       .rows = {Trace::kRowEvents}},
      {.id = Trace::kClassMainProgramResumed,
       .name = "Main program resumed",
       .role = AnnotationRole::control,
       .rows = {Trace::kRowEvents}},
      {.id = Trace::kClassAsleep, .name = "CPU asleep", .role = AnnotationRole::info, .rows = {Trace::kRowEvents}},
      {.id = Trace::kClassCounters,
       .name = "Counter overflow",
       .format = ValueFormat::hex,
       .hexDigits = 2,
       .role = AnnotationRole::info,
       .rows = {Trace::kRowEvents}},
      {.id = Trace::kClassByte,
       .name = "Byte",
       .format = ValueFormat::hex,
       .hexDigits = 2,
       .role = AnnotationRole::data,
       .rows = {Trace::kRowBytes}},
      {.id = Trace::kClassOtherByte,
       .name = "Other source",
       .format = ValueFormat::hex,
       .hexDigits = 2,
       .role = AnnotationRole::info,
       .rows = {Trace::kRowBytes}},
  };
  for (const NamedException& exception : kNamedExceptions) {
    const uint32_t first = Trace::exceptionClass(exception.number);
    d.classes.push_back({.id = first,
                         .name = std::format("{} entered", exception.name),
                         .role = AnnotationRole::start,
                         .rows = {Trace::kRowEvents}});
    d.classes.push_back({.id = first + 1,
                         .name = std::format("{} left", exception.name),
                         .role = AnnotationRole::stop,
                         .rows = {Trace::kRowEvents}});
    d.classes.push_back({.id = first + 2,
                         .name = std::format("{} resumed", exception.name),
                         .role = AnnotationRole::control,
                         .rows = {Trace::kRowEvents}});
  }
  for (uint32_t c = 0; c < Trace::kComparators; ++c) {
    const uint32_t first = Trace::kFirstWatchClass + c * Trace::kWatchClassesPerComparator;
    d.classes.push_back({.id = first,
                         .name = std::format("Watch {} program counter", c),
                         .format = ValueFormat::hex,
                         .hexDigits = 8,
                         .role = AnnotationRole::address,
                         .rows = {Trace::kRowEvents}});
    d.classes.push_back({.id = first + 1,
                         .name = std::format("Watch {} address", c),
                         .format = ValueFormat::hex,
                         .hexDigits = 4,
                         .role = AnnotationRole::address,
                         .rows = {Trace::kRowEvents}});
    d.classes.push_back({.id = first + 2,
                         .name = std::format("Watch {} read", c),
                         .format = ValueFormat::hex,
                         .hexDigits = 2,
                         .role = AnnotationRole::data,
                         .rows = {Trace::kRowEvents}});
    d.classes.push_back({.id = first + 3,
                         .name = std::format("Watch {} write", c),
                         .format = ValueFormat::hex,
                         .hexDigits = 2,
                         .role = AnnotationRole::data,
                         .rows = {Trace::kRowEvents}});
    d.classes.push_back({.id = first + 4,
                         .name = std::format("Watch {} match", c),
                         .role = AnnotationRole::info,
                         .rows = {Trace::kRowEvents}});
  }
  for (uint32_t port = 0; port < Trace::kPorts; ++port) {
    d.classes.push_back({.id = Trace::kFirstPortClass + port,
                         .name = std::format("Port {}", port),
                         .format = ValueFormat::hex,
                         .role = AnnotationRole::data,
                         .rows = {Trace::kRowPorts}});
  }
  d.rows = {{Trace::kRowLines, "Lines"},        {Trace::kRowLog, "Log"},
            {Trace::kRowPorts, "Other ports"},  {Trace::kRowEvents, "Events"},
            {Trace::kRowTime, "Time"},          {Trace::kRowErrors, "Errors"},
            {Trace::kRowBytes, "Trace bytes"}};
  d.outputs = {{.name = "bytes", .description = "bytes of chosen trace source", .width = 8, .display = "Bytes"}};
}

void LogLines::add(std::span<const TraceByte> written) {
  for (const TraceByte& character : written) {
    const bool fillsWiderWrite = character.value == 0 && written.size() > 1;
    if (!fillsWiderWrite) add(character);
  }
}

void LogLines::noCharacterBefore(uint64_t sample) {
  if (sample >= closesAt_) show();
}

void LogLines::show() {
  if (text_.empty()) return;
  out_.emitBytes(begin_, end_, Trace::kRowLines, Trace::kClassLine, text_);
  text_.clear();
  closesAt_ = UINT64_MAX;
}

void LogLines::add(const TraceByte& character) {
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

void PacketSense::note(const ItmPacket& packet) {
  const bool unknown = packet.kind == ItmKind::unknown;
  const bool sameUnknownKindAgain = unknown && packet.value == lastUnknownHeader_;
  if (unknown) lastUnknownHeader_ = packet.value;
  lastPackets_ = (lastPackets_ << 1) | (unknown && !sameUnknownKindAgain ? 1u : 0u);
  if (packets_ < kPacketsJudged) ++packets_;
  const int senseless = std::popcount(lastPackets_);
  if (packets_ == kPacketsJudged && senseless <= kSenselessInGoodStream) wasGood_ = true;
  if (wasGood_ && senseless >= kSenselessInLostStream) lost_ = true;
}

void TraceOutput::sourceByte(bool chosen, const TraceByte& byte) {
  if (settings_.showBytes) {
    out_.emit(byte.begin, byte.end, Trace::kRowBytes, chosen ? Trace::kClassByte : Trace::kClassOtherByte,
              byte.value);
  }
  if (!chosen) return;
  bytes_.put(byte.begin, byte.end, plugin::kItemData, byte.value);
  itm_.byte(byte);
}

void TraceOutput::lost() {
  itm_.finish();
  itm_.restart();
  sense_.restart();
  lines_.show();
}

void TraceOutput::discardUnproven() {
  if (!itm_.isSearching()) return;
  itm_.restart();
  sense_.restart();
}

void TraceOutput::finish() {
  itm_.finish();
  lines_.show();
}

void TraceOutput::closeSilentLine(uint64_t reached) {
  lines_.noCharacterBefore((std::min)(reached, itm_.oldestOpen()));
}

uint64_t TraceOutput::oldestOpen() const { return (std::min)(itm_.oldestOpen(), lines_.oldestOpen()); }

void TraceOutput::packet(const ItmPacket& packet) {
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

}
