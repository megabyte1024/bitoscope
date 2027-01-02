/*
 * SPDX-License-Identifier: MIT
 */

#include "native_jtag.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>

namespace bitoscope::decoders_lowlevel {

using plugin::DecoderDeclaration;

namespace {

constexpr TapIds kIds{
    .rows = {.state = NativeJtag::kRowState,
             .tdi = NativeJtag::kRowTdi,
             .tdo = NativeJtag::kRowTdo,
             .tdiHex = NativeJtag::kRowTdiHex,
             .tdoHex = NativeJtag::kRowTdoHex,
             .tdiBits = NativeJtag::kRowTdiBits,
             .tdoBits = NativeJtag::kRowTdoBits,
             .errors = NativeJtag::kRowErrors},
    .classes = {.firstState = NativeJtag::kClassFirstState,
                .instruction = NativeJtag::kClassInstruction,
                .data = NativeJtag::kClassData,
                .instructionHex = NativeJtag::kClassInstructionHex,
                .dataHex = NativeJtag::kClassDataHex,
                .incompleteShift = NativeJtag::kClassIncompleteShift,
                .bit = NativeJtag::kClassBit}};

}

DecoderDeclaration NativeJtag::declaration() const {
  DecoderDeclaration d;
  d.name = "jtag";
  d.display = "JTAG";
  d.version = "0.6.0";
  d.channels = {{.name = "tck", .description = "test clock", .display = "TCK"},
                {.name = "tms", .description = "test mode select", .display = "TMS"},
                {.name = "tdi", .description = "data into chain", .display = "TDI"},
                {.name = "tdo", .description = "data out of chain", .display = "TDO"},
                {.name = "trst", .description = "reset of TAP, active low", .optional = true, .display = "TRST"},
                {.name = "srst", .description = "reset of system, active low", .optional = true, .display = "SRST"}};
  d.options = {{.name = "show_bits",
                .description = "one annotation per shifted bit",
                .defaultValue = "yes",
                .allowedValues = {"yes", "no"},
                .display = "Show bits"}};
  addStateAndShiftClasses(d, kIds);
  d.classes.push_back({.id = kClassResetActive,
                       .name = "Reset line active",
                       .role = plugin::AnnotationRole::start,
                       .rows = {kRowTrst, kRowSrst}});
  addShiftedBitClass(d, kIds);
  d.rows = {{kRowState, "State"},       {kRowTdiBits, "TDI bits"}, {kRowTdiHex, "TDI hex"}, {kRowTdi, "TDI"},
            {kRowTdoBits, "TDO bits"}, {kRowTdoHex, "TDO hex"},   {kRowTdo, "TDO"},        {kRowTrst, "TRST", "trst"},
            {kRowSrst, "SRST", "srst"}, {kRowErrors, "Errors"}};
  d.outputs = {shiftsOutput()};
  return d;
}

namespace {

constexpr uint64_t kNone = UINT64_MAX;

class JtagJob {
 public:
  JtagJob(plugin::Annotations& out, plugin::StreamWriter shifts, bool showBits)
      : out_(out), tap_(out, shifts, kIds, showBits) {}

  void setTrst(uint64_t at, bool low) {
    if (low && trstLowSince_ == kNone) tap_.reset(at);
    setResetLine(at, low, trstLowSince_, NativeJtag::kRowTrst);
  }

  void setSrst(uint64_t at, bool low) { setResetLine(at, low, srstLowSince_, NativeJtag::kRowSrst); }

  void clock(uint64_t at, bool tms, ChainBit bit) {
    if (trstLowSince_ == kNone) tap_.clock(at, tms, bit);
  }

  uint64_t oldestOpen() const { return (std::min)(tap_.oldestOpen(), srstLowSince_); }

  void finish(uint64_t end) {
    tap_.finish(end);
    setResetLine(end, false, trstLowSince_, NativeJtag::kRowTrst);
    setResetLine(end, false, srstLowSince_, NativeJtag::kRowSrst);
  }

 private:
  void setResetLine(uint64_t at, bool low, uint64_t& lowSince, uint32_t row) {
    if (low == (lowSince != kNone)) return;
    if (!low) out_.emit(lowSince, at, row, NativeJtag::kClassResetActive, 0);
    lowSince = low ? at : kNone;
  }

  plugin::Annotations& out_;
  TapReading tap_;
  uint64_t trstLowSince_ = kNone;
  uint64_t srstLowSince_ = kNone;
};

struct JtagLines {
  uint32_t tck = 0;
  std::array<uint32_t, 3> tmsTdiTdo{};
  std::optional<uint32_t> trst;
  std::optional<uint32_t> srst;
};

std::optional<uint64_t> walk(plugin::DecodeInput& input, const JtagLines& lines, JtagJob& job) {
  const auto clock = [&job](const auto& c) { job.clock(c.at(), c.sampled(0), {c.sampled(1), c.sampled(2)}); };
  const plugin::WatchedLine tck{lines.tck, plugin::Edge::rising};
  if (!lines.trst && !lines.srst) {
    return plugin::forEachChange(
        input, std::array{tck}, lines.tmsTdiTdo, [](uint32_t) { return true; },
        [&clock](const auto& c) {
          clock(c);
          return true;
        });
  }
  const auto setResetLines = [&](uint64_t at, bool trst, bool srst) {
    if (lines.trst) job.setTrst(at, !trst);
    if (lines.srst) job.setSrst(at, !srst);
  };
  const std::array watched{tck, plugin::WatchedLine{lines.trst.value_or(lines.tck), plugin::Edge::any},
                           plugin::WatchedLine{lines.srst.value_or(lines.tck), plugin::Edge::any}};
  return plugin::forEachChange(
      input, watched, lines.tmsTdiTdo,
      [&setResetLines](uint32_t levels) {
        setResetLines(0, (levels & 2u) != 0, (levels & 4u) != 0);
        return true;
      },
      [&](const auto& c) {
        setResetLines(c.at(), c.after(1), c.after(2));
        if (c.changed(0)) clock(c);
        return true;
      });
}

}

std::expected<void, std::string> NativeJtag::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                    plugin::Annotations& out) {
  const auto tck = job.channel("tck");
  const auto tms = job.channel("tms");
  const auto tdi = job.channel("tdi");
  const auto tdo = job.channel("tdo");
  if (!tck || !tms || !tdi || !tdo) return std::unexpected("JTAG needs TCK, TMS, TDI and TDO");
  const auto shifts = out.output(job, "shifts");
  if (!shifts) return std::unexpected(shifts.error());
  JtagJob jtag(out, *shifts, job.option("show_bits") == "yes");
  auto oldestOpen = [&jtag] { return jtag.oldestOpen(); };
  input.onProgress(oldestOpen);
  const JtagLines lines{*tck, {*tms, *tdi, *tdo}, job.channel("trst"), job.channel("srst")};
  if (const auto end = walk(input, lines, jtag)) jtag.finish(*end);
  return {};
}

}
