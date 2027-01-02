/*
 * SPDX-License-Identifier: MIT
 */

#include "native_i2s.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "numbers_as_text.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::OptionType;
using plugin::RowRule;
using plugin::ValueFormat;

DecoderDeclaration NativeI2s::declaration() const {
  DecoderDeclaration d;
  d.name = "i2s";
  d.display = "I\xC2\xB2" "S";
  d.version = "0.6.0";
  d.channels = {{.name = "sck", .description = "bit clock", .display = "SCK"},
                {.name = "ws", .description = "word select, or frame sync of TDM", .display = "WS"},
                {.name = "sd", .description = "data", .display = "SD"},
                {.name = "sd2", .description = "second data line", .optional = true, .display = "SD2"}};
  d.options = {
      {.name = "format",
       .description = "place of word between edges of WS",
       .defaultValue = "i2s",
       .allowedValues = {{"i2s", "I\xC2\xB2" "S"},
                         {"left_justified", "Left-justified"},
                         {"right_justified", "Right-justified"},
                         {"tdm", "TDM"}},
       .display = "Format"},
      {.name = "word_bits",
       .description = "bits per word",
       .type = OptionType::integer,
       .defaultValue = "16",
       .min = 8,
       .max = kMaxWordBits,
       .display = "Word size"},
      {.name = "slots",
       .description = "slots per frame, for TDM",
       .type = OptionType::integer,
       .defaultValue = "8",
       .min = 2,
       .max = kMaxSlots,
       .display = "TDM slots"},
      {.name = "slot_bits",
       .description = "clocks per slot, for TDM",
       .type = OptionType::integer,
       .defaultValue = "32",
       .min = 8,
       .max = kMaxWordBits,
       .display = "TDM slot size"},
      {.name = "sync_delay",
       .description = "clocks from frame sync to first bit, for TDM",
       .type = OptionType::integer,
       .defaultValue = "1",
       .min = 0,
       .max = 1,
       .display = "TDM sync delay"},
      {.name = "clock_edge",
       .description = "clock edge at which lines are read",
       .defaultValue = "rising",
       .allowedValues = {"rising", "falling"},
       .display = "Clock edge"},
      {.name = "ws_polarity",
       .description = "inverted: left and right changed over, or frame sync active low",
       .defaultValue = "normal",
       .allowedValues = {"normal", "inverted"},
       .display = "WS polarity"},
      {.name = "show_bits",
       .description = "one annotation per data bit",
       .defaultValue = "yes",
       .allowedValues = {"yes", "no"},
       .display = "Show bits"},
  };
  std::vector<uint32_t> hexClasses;
  const auto addWord = [&](uint32_t place, std::string_view name) {
    d.classes.push_back({.id = kClassLeft + place,
                         .name = std::string(name),
                         .format = ValueFormat::text,
                         .role = AnnotationRole::data,
                         .rows = {kRowValues, kRowValues2}});
    d.classes.push_back({.id = kClassLeftHex + place,
                         .name = std::string(name),
                         .format = ValueFormat::hex,
                         .hexDigitsOption = "word_bits",
                         .role = AnnotationRole::data,
                         .rows = {kRowHex, kRowHex2}});
    hexClasses.push_back(kClassLeftHex + place);
  };
  addWord(kClassLeft, "Left");
  addWord(kClassRight, "Right");
  for (uint32_t slot = 0; slot < kMaxSlots; ++slot) addWord(kClassFirstSlot + slot, std::format("Slot {}", slot));
  d.classes.push_back({.id = kClassShortSlot,
                       .name = "Short slot",
                       .format = ValueFormat::nOfM,
                       .role = AnnotationRole::error,
                       .rows = {kRowErrors}});
  d.classes.push_back({.id = kClassMissingSlots,
                       .name = "Missing slots",
                       .format = ValueFormat::decimal,
                       .role = AnnotationRole::error,
                       .rows = {kRowErrors}});
  d.classes.push_back({.id = kClassBit,
                       .format = ValueFormat::decimal,
                       .role = AnnotationRole::bit,
                       .rows = {kRowBits, kRowBits2}});
  d.rows = {{kRowBits, "SD bits"},           {kRowHex, "SD hex"},           {kRowValues, "SD"},
            {kRowBits2, "SD2 bits", "sd2"}, {kRowHex2, "SD2 hex", "sd2"}, {kRowValues2, "SD2", "sd2"},
            {kRowErrors, "Errors"}};
  const auto addBits = [&](uint32_t row, uint32_t sourceRow, std::string_view line) {
    d.rowSources.push_back({.row = row,
                            .cls = kClassBit,
                            .sourceRow = sourceRow,
                            .sourceClasses = hexClasses,
                            .enableOption = "show_bits",
                            .rule = RowRule::clockEdges,
                            .edges = {.clockChannel = "sck", .dataChannel = std::string(line), .countOption = "word_bits"}});
  };
  addBits(kRowBits, kRowHex, "sd");
  addBits(kRowBits2, kRowHex2, "sd2");
  const auto addOutput = [&](std::string_view line, std::string_view display) {
    d.outputs.push_back({.name = std::string(line),
                         .description = std::format("words of each frame on {}", display),
                         .type = plugin::StreamType::packets,
                         .widthOption = "word_bits",
                         .requiresChannel = std::string(line),
                         .display = std::string(display),
                         .carries = "i2s"});
  };
  addOutput("sd", "SD");
  addOutput("sd2", "SD2");
  return d;
}

std::expected<void, std::string> NativeI2s::check(const plugin::DecodeJob& job) const {
  const int64_t slot = job.optionInt("slot_bits").value_or(kMaxWordBits);
  const int64_t word = job.optionInt("word_bits").value_or(0);
  if (job.option("format") == "tdm" && slot < word) {
    return std::unexpected(std::format("TDM slot of {} clocks has no room for word of {} bits", slot, word));
  }
  return {};
}

namespace {

struct Framing {
  bool tdm = false;
  bool wordEndsSlot = false;
  bool firstBitOneClockAfterWs = false;
  bool firstPlaceWhenHigh = false;
  uint32_t wordBits = 0;
  uint32_t places = 2;
  uint32_t slotBits = 0;
};

Framing framingOf(const plugin::DecodeJob& job) {
  const std::string_view format = job.option("format");
  const auto number = [&job](std::string_view name) { return static_cast<uint32_t>(job.optionInt(name).value_or(0)); };
  Framing f;
  f.tdm = format == "tdm";
  f.wordEndsSlot = format == "right_justified";
  f.firstBitOneClockAfterWs = f.tdm ? number("sync_delay") == 1 : format == "i2s";
  f.firstPlaceWhenHigh = (format != "i2s") != (job.option("ws_polarity") == "inverted");
  f.wordBits = number("word_bits");
  if (f.tdm) {
    f.places = number("slots");
    f.slotBits = number("slot_bits");
  }
  return f;
}

struct DataLine {
  uint32_t valueRow = 0;
  uint32_t hexRow = 0;
  plugin::StreamWriter output{};
  uint64_t bits = 0;
};

class I2sJob {
 public:
  I2sJob(plugin::Annotations& out, const Framing& framing, std::span<DataLine> lines)
      : out_(out), framing_(framing), lines_(lines) {}

  void clock(uint64_t at, bool ws, const std::array<bool, NativeI2s::kDataLines>& data) {
    const bool firstPlace = ws == framing_.firstPlaceWhenHigh;
    const bool begins = clocked_ && firstPlace != firstPlace_ && (firstPlace || !framing_.tdm);
    if (!clocked_ && framing_.wordEndsSlot) openSlot(firstPlace, false);
    clocked_ = true;
    firstPlace_ = firstPlace;
    if (framing_.firstBitOneClockAfterWs) {
      if (open_) takeBit(at, data);
      if (begins) closeSlot(at, at + 1);
    } else if (begins) {
      closeSlot(at, at);
    }
    if (begins) openSlot(firstPlace, true);
    if (!framing_.firstBitOneClockAfterWs && open_) takeBit(at, data);
  }

  void finish(uint64_t end) { breakPacket(end - 1); }

  uint64_t oldestOpen() const {
    if (!open_ || bits_ == 0) return UINT64_MAX;
    if (framing_.wordEndsSlot) return clockBack((std::min)(bits_, uint64_t{framing_.wordBits}));
    return bits_ < framing_.wordBits ? first_ : UINT64_MAX;
  }

 private:
  uint64_t clockBack(uint64_t clocks) const { return clockAt_[(bits_ - clocks) % clockAt_.size()]; }

  void openSlot(bool firstPlace, bool beginSeen) {
    open_ = true;
    beginSeen_ = beginSeen;
    place_ = framing_.tdm || firstPlace ? 0 : 1;
    bits_ = 0;
  }

  void takeBit(uint64_t at, const std::array<bool, NativeI2s::kDataLines>& data) {
    if (bits_ == 0) first_ = at;
    if (framing_.wordEndsSlot) clockAt_[bits_ % clockAt_.size()] = at;
    for (size_t i = 0; i < lines_.size(); ++i) lines_[i].bits = (lines_[i].bits << 1) | (data[i] ? 1u : 0u);
    ++bits_;
    if (!framing_.wordEndsSlot && bits_ == framing_.wordBits) showWord(first_, at + 1);
    if (framing_.tdm && bits_ == framing_.slotBits) {
      bits_ = 0;
      open_ = ++place_ < framing_.places;
    }
  }

  void closeSlot(uint64_t at, uint64_t end) {
    if (!open_) return;
    const bool whole = bits_ >= framing_.wordBits;
    const uint32_t missing = framing_.places - place_ - (whole ? 1 : 0);
    if (framing_.wordEndsSlot && whole) {
      showWord(clockBack(framing_.wordBits), at);
    } else if (bits_ > 0 && !whole) {
      if (!beginSeen_) return;
      out_.emit(first_, end, NativeI2s::kRowErrors, NativeI2s::kClassShortSlot,
                bits_ | (uint64_t{framing_.wordBits} << 32));
      breakPacket(at);
    } else if (framing_.tdm && missing > 0) {
      out_.emit(at, at + 1, NativeI2s::kRowErrors, NativeI2s::kClassMissingSlots, missing);
      breakPacket(at);
    }
  }

  void showWord(uint64_t begin, uint64_t end) {
    const uint32_t cls = framing_.tdm ? NativeI2s::kClassFirstSlot + place_ : NativeI2s::kClassLeft + place_;
    const bool beginsPacket = !packetOpen_;
    packetOpen_ = place_ + 1 < framing_.places;
    for (const DataLine& line : lines_) {
      const uint64_t value = line.bits & ((uint64_t{1} << framing_.wordBits) - 1);
      const uint64_t sign = uint64_t{1} << (framing_.wordBits - 1);
      const std::string text =
          display_text::withThousandsSigned(static_cast<int64_t>(value ^ sign) - static_cast<int64_t>(sign));
      out_.emitBytes(begin, end, line.valueRow, cls, std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
      out_.emit(begin, end, line.hexRow, NativeI2s::kClassLeftHex + cls, value);
      if (beginsPacket) line.output.put(begin, end, plugin::kItemBegin, place_);
      line.output.put(begin, end, plugin::kItemData, value);
      if (!packetOpen_) line.output.put(end - 1, end, plugin::kItemBoundary, 0);
    }
  }

  void breakPacket(uint64_t at) {
    if (!std::exchange(packetOpen_, false)) return;
    for (const DataLine& line : lines_) line.output.put(at, at + 1, plugin::kItemBoundary, 0, plugin::kItemDamaged);
  }

  plugin::Annotations& out_;
  Framing framing_;
  std::span<DataLine> lines_;

  bool clocked_ = false;
  bool firstPlace_ = false;
  bool open_ = false;
  bool beginSeen_ = false;
  bool packetOpen_ = false;
  uint32_t place_ = 0;
  uint64_t bits_ = 0;
  uint64_t first_ = 0;
  std::array<uint64_t, NativeI2s::kMaxWordBits> clockAt_{};
};

}

std::expected<void, std::string> NativeI2s::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                   plugin::Annotations& out) {
  const auto sck = job.channel("sck");
  const auto ws = job.channel("ws");
  const auto sd = job.channel("sd");
  const auto sd2 = job.channel("sd2");
  if (!sck || !ws || !sd) return std::unexpected("I\xC2\xB2" "S needs SCK, WS and SD");
  std::array<DataLine, kDataLines> lines{{{.valueRow = kRowValues, .hexRow = kRowHex},
                                          {.valueRow = kRowValues2, .hexRow = kRowHex2}}};
  for (const auto& [name, line] : {std::pair{"sd", &lines[0]}, std::pair{"sd2", &lines[1]}}) {
    const auto output = out.output(job, name);
    if (!output) return std::unexpected(output.error());
    line->output = *output;
  }
  I2sJob i2s(out, framingOf(job), std::span(lines).first(sd2 ? 2 : 1));
  auto oldestOpen = [&i2s] { return i2s.oldestOpen(); };
  input.onProgress(oldestOpen);

  const plugin::Edge edge = job.option("clock_edge") == "falling" ? plugin::Edge::falling : plugin::Edge::rising;
  const auto end = plugin::forEachChange(
      input, std::array<plugin::WatchedLine, 1>{{{*sck, edge}}}, std::array<uint32_t, 3>{*ws, *sd, sd2.value_or(*sd)},
      [](uint32_t) { return true; },
      [&i2s](const auto& c) {
        i2s.clock(c.at(), c.sampled(0), {c.sampled(1), c.sampled(2)});
        return true;
      });
  if (end) i2s.finish(*end);
  return {};
}

}
