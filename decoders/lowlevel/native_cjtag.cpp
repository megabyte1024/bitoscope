/*
 * SPDX-License-Identifier: MIT
 */

#include "native_cjtag.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>

#include "cjtag_link.h"
#include "jtag_shifts.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::ValueFormat;

namespace {

using N = NativeCjtag;

struct Kind {
  uint32_t id;
  std::string_view name;
  ValueFormat format;
  AnnotationRole role;
  uint32_t row;
  uint32_t hexDigits = 0;
};

using enum ValueFormat;
using Role = AnnotationRole;

constexpr std::array kKinds{
    Kind{N::kClassBitTmsc, "TMSC", decimal, Role::bit, N::kRowBits},
    Kind{N::kClassBitNtdi, "nTDI", decimal, Role::bit, N::kRowBits},
    Kind{N::kClassBitTms, "TMS", decimal, Role::bit, N::kRowBits},
    Kind{N::kClassBitRdy, "RDY", decimal, Role::bit, N::kRowBits},
    Kind{N::kClassBitTdo, "TDO", decimal, Role::bit, N::kRowBits},
    Kind{N::kClassBitOac, "OAC", decimal, Role::bit, N::kRowBits},
    Kind{N::kClassBitEc, "EC", decimal, Role::bit, N::kRowBits},
    Kind{N::kClassBitRegister, "Register bit", decimal, Role::bit, N::kRowBits},
    Kind{N::kClassBitCp, "CP", decimal, Role::bit, N::kRowBits},
    Kind{N::kClassCustomEscape, "Custom escape", decimal, Role::control, N::kRowEscapes},
    Kind{N::kClassDeselectionEscape, "Deselection escape", decimal, Role::stop, N::kRowEscapes},
    Kind{N::kClassSelectionEscape, "Selection escape", decimal, Role::start, N::kRowEscapes},
    Kind{N::kClassResetEscape, "Reset escape", decimal, Role::start, N::kRowEscapes},
    Kind{N::kClassActivationCode, "Activation code", hex, Role::control, N::kRowControl, 1},
    Kind{N::kClassExtensionCode, "Extension code", hex, Role::control, N::kRowControl, 1},
    Kind{N::kClassRegisterState, "Register state", hex, Role::data, N::kRowControl, 6},
    Kind{N::kClassCheckPacket, "Check packet", none, Role::info, N::kRowControl},
    Kind{N::kClassCheckReset, "Check packet with reset", none, Role::start, N::kRowControl},
    Kind{N::kClassJscan0, "JScan0", none, Role::ok, N::kRowControl},
    Kind{N::kClassJscan0 + 1, "JScan1", none, Role::ok, N::kRowControl},
    Kind{N::kClassJscan0 + 2, "JScan2", none, Role::ok, N::kRowControl},
    Kind{N::kClassJscan0 + 3, "JScan3", none, Role::ok, N::kRowControl},
    Kind{N::kClassOscan0, "OScan0", none, Role::ok, N::kRowControl},
    Kind{N::kClassOscan1, "OScan1", none, Role::ok, N::kRowControl},
    Kind{N::kClassOscan0 + 2, "OScan2", none, Role::control, N::kRowControl},
    Kind{N::kClassOscan0 + 3, "OScan3", none, Role::control, N::kRowControl},
    Kind{N::kClassOscan0 + 4, "OScan4", none, Role::control, N::kRowControl},
    Kind{N::kClassOscan0 + 5, "OScan5", none, Role::control, N::kRowControl},
    Kind{N::kClassOscan0 + 6, "OScan6", none, Role::control, N::kRowControl},
    Kind{N::kClassOscan0 + 7, "OScan7", none, Role::control, N::kRowControl},
    Kind{N::kClassReservedFormat, "Reserved format", decimal, Role::control, N::kRowControl},
    Kind{N::kClassZeroBitScan, "Zero-bit scan", decimal, Role::control, N::kRowCommands},
    Kind{N::kClassLevelLocked, "Control level locked", decimal, Role::control, N::kRowCommands},
    Kind{N::kClassStmc, "STMC", decimal, Role::address, N::kRowCommands},
    Kind{N::kClassStc1, "STC1", decimal, Role::address, N::kRowCommands},
    Kind{N::kClassStc2, "STC2", decimal, Role::address, N::kRowCommands},
    Kind{N::kClassStfmt, "STFMT", decimal, Role::address, N::kRowCommands},
    Kind{N::kClassMss, "MSS", decimal, Role::address, N::kRowCommands},
    Kind{N::kClassCce, "CCE", decimal, Role::address, N::kRowCommands},
    Kind{N::kClassScnb, "SCNB", decimal, Role::address, N::kRowCommands},
    Kind{N::kClassReservedCommand, "Reserved command", decimal, Role::error, N::kRowCommands},
    Kind{N::kClassUnknownCode, "Unknown activation code", hex, Role::error, N::kRowErrors, 1},
    Kind{N::kClassUnsupportedFormat, "Unsupported scan format", decimal, Role::error, N::kRowErrors},
    Kind{N::kClassUnsupportedDelay, "Unsupported delay control", decimal, Role::error, N::kRowErrors},
    Kind{N::kClassLongScan, "Command scan too long", decimal, Role::error, N::kRowErrors},
};

constexpr bool idsFollowPositions() {
  for (uint32_t i = 0; i < kKinds.size(); ++i) {
    if (kKinds[i].id != i) return false;
  }
  return kKinds.size() == N::kClassFirstState;
}
static_assert(idsFollowPositions(), "each kind of this table has the id of its place");

}

DecoderDeclaration NativeCjtag::declaration() const {
  DecoderDeclaration d;
  d.name = "cjtag";
  d.display = "cJTAG";
  d.version = "0.6.0";
  d.channels = {{.name = "tckc", .description = "test clock", .display = "TCKC"},
                {.name = "tmsc", .description = "serial data", .display = "TMSC"}};
  d.options = {{.name = "format",
                .description = "scan format at start of capture, for capture that begins after activation",
                .defaultValue = "auto",
                .allowedValues = {"auto", "jscan", "oscan0", "oscan1"},
                .display = "Format at start"},
               {.name = "show_bits",
                .description = "one annotation per clock and per shifted bit",
                .defaultValue = "yes",
                .allowedValues = {"yes", "no"},
                .display = "Show bits"}};
  for (const Kind& kind : kKinds) {
    d.classes.push_back({.id = kind.id,
                         .name = std::string(kind.name),
                         .format = kind.format,
                         .hexDigits = kind.hexDigits,
                         .role = kind.role,
                         .rows = {kind.row}});
  }
  addStateAndShiftClasses(d, kTapIds);
  addShiftedBitClass(d, kTapIds);
  d.rows = {{kRowBits, "Bits"},         {kRowEscapes, "Escapes"}, {kRowControl, "Control"}, {kRowCommands, "Commands"},
            {kRowState, "State"},       {kRowTdiBits, "TDI bits"}, {kRowTdiHex, "TDI hex"}, {kRowTdi, "TDI"},
            {kRowTdoBits, "TDO bits"}, {kRowTdoHex, "TDO hex"},   {kRowTdo, "TDO"},        {kRowErrors, "Errors"}};
  d.outputs = {shiftsOutput()};
  return d;
}

namespace {

struct StartFormat {
  std::string_view name;
  CjtagMode mode;
};

constexpr std::array<StartFormat, 4> kStartFormats{{{"auto", CjtagMode::unknown},
                                                    {"jscan", CjtagMode::standard},
                                                    {"oscan0", CjtagMode::oscan0},
                                                    {"oscan1", CjtagMode::oscan1}}};

CjtagMode startModeOf(std::string_view format) {
  return std::ranges::find(kStartFormats, format, &StartFormat::name)->mode;
}

}

std::expected<void, std::string> NativeCjtag::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                     plugin::Annotations& out) {
  const auto tckc = job.channel("tckc");
  const auto tmsc = job.channel("tmsc");
  if (!tckc || !tmsc) return std::unexpected("cJTAG needs TCKC and TMSC");
  const auto shifts = out.output(job, "shifts");
  if (!shifts) return std::unexpected(shifts.error());
  CjtagLink link(out, *shifts, startModeOf(job.option("format")), job.option("show_bits") == "yes");
  auto oldestOpen = [&link] { return link.oldestOpen(); };
  input.onProgress(oldestOpen);
  const std::array watched{plugin::WatchedLine{*tckc, plugin::Edge::any}, plugin::WatchedLine{*tmsc, plugin::Edge::any}};
  const auto end = plugin::forEachChange(
      input, watched, std::array<uint32_t, 0>{}, [](uint32_t) { return true; },
      [&link](const auto& c) {
        if (!c.changed(0)) {
          if (c.after(0)) link.dataEdge();
        } else if (c.after(0)) {
          link.rise(c.at(), c.after(1));
        } else {
          link.fall(c.at());
        }
        return true;
      });
  if (end) link.finish(*end);
  return {};
}

}
