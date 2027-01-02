/*
 * SPDX-License-Identifier: MIT
 */

#include "native_mdio.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "numbers_as_text.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::ValueFormat;

DecoderDeclaration NativeMdio::declaration() const {
  DecoderDeclaration d;
  d.name = "mdio";
  d.display = "MDIO";
  d.version = "0.6.0";
  d.channels = {{.name = "mdc", .description = "clock", .display = "MDC"},
                {.name = "mdio", .description = "data", .display = "MDIO"}};
  d.options = {
      {.name = "show_bits",
       .description = "one annotation per clock",
       .defaultValue = "yes",
       .allowedValues = {"yes", "no"},
       .display = "Show bits"},
  };
  const auto add = [&d](uint32_t id, std::string_view name, AnnotationRole role, std::vector<uint32_t> rows,
                        ValueFormat format = ValueFormat::none, uint32_t digits = 0) {
    d.classes.push_back(
        {.id = id, .name = std::string(name), .format = format, .hexDigits = digits, .role = role, .rows = std::move(rows)});
  };
  const auto field = [&add](uint32_t id, std::string_view name, AnnotationRole role, uint32_t digits) {
    add(id, name, role, {kRowFields}, ValueFormat::hex, digits);
  };
  add(kClassFrame, "", AnnotationRole::data, {kRowFrames}, ValueFormat::text);
  add(kClassPreamble, "Preamble", AnnotationRole::info, {kRowFields}, ValueFormat::text);
  field(kClassStart, "Start", AnnotationRole::start, 1);
  field(kClassRead, "Read", AnnotationRole::control, 1);
  field(kClassWrite, "Write", AnnotationRole::control, 1);
  field(kClassAddress, "Address", AnnotationRole::control, 1);
  field(kClassReadIncrement, "Read and increment", AnnotationRole::control, 1);
  field(kClassPhy, "PHY", AnnotationRole::address, 2);
  field(kClassRegister, "Register", AnnotationRole::address, 2);
  field(kClassPort, "Port", AnnotationRole::address, 2);
  field(kClassDevice, "Device", AnnotationRole::address, 2);
  field(kClassTurnaround, "Turnaround", AnnotationRole::control, 1);
  field(kClassData, "Data", AnnotationRole::data, 4);
  field(kClassRegisterAddress, "Register address", AnnotationRole::address, 4);
  add(kClassWrongOperation, "Wrong operation", AnnotationRole::error, {kRowFields, kRowErrors}, ValueFormat::hex, 1);
  add(kClassWrongTurnaround, "Wrong turnaround", AnnotationRole::error, {kRowErrors}, ValueFormat::hex, 1);
  add(kClassNoAnswer, "No answer", AnnotationRole::error, {kRowErrors});
  add(kClassIncompleteFrame, "Incomplete frame", AnnotationRole::error, {kRowErrors});
  add(kClassBit, "", AnnotationRole::bit, {kRowBits}, ValueFormat::decimal);
  d.rows = {{kRowBits, "Bits"}, {kRowFields, "Fields"}, {kRowFrames, "Frames"}, {kRowErrors, "Errors"}};
  d.outputs = {{.name = "frames",
                .description = "header and data of each frame",
                .type = plugin::StreamType::packets,
                .width = 16,
                .display = "Frames",
                .carries = "mdio"}};
  return d;
}

namespace {

constexpr uint32_t kFrameBits = 32;
constexpr uint32_t kDevices = 32;

constexpr std::array<std::string_view, 16> kRegisterNames{"Control",
                                                          "Status",
                                                          "PHY identifier 1",
                                                          "PHY identifier 2",
                                                          "Auto-negotiation advertisement",
                                                          "Link partner ability",
                                                          "Auto-negotiation expansion",
                                                          "Auto-negotiation next page",
                                                          "Link partner next page",
                                                          "1000BASE-T control",
                                                          "1000BASE-T status",
                                                          "PSE control",
                                                          "PSE status",
                                                          "MMD access control",
                                                          "MMD access data",
                                                          "Extended status"};

std::string_view deviceName(uint32_t device) {
  switch (device) {
    case 1: return "PMA/PMD";
    case 2: return "WIS";
    case 3: return "PCS";
    case 4: return "PHY XS";
    case 5: return "DTE XS";
    case 6: return "TC";
    case 7: return "Auto-negotiation";
    case 29: return "Clause 22 extension";
    case 30: return "Vendor specific 1";
    case 31: return "Vendor specific 2";
    default: return {};
  }
}

class MdioJob {
 public:
  MdioJob(plugin::Annotations& out, plugin::StreamWriter frames, bool showBits)
      : out_(out), frames_(frames), showBits_(showBits) {}

  void clock(uint64_t at, bool bit) {
    showBit(at);
    bitAt_ = at;
    bit_ = bit;
    if (inFrame_) {
      frameBit(at, bit);
    } else {
      idleBit(at, bit);
    }
  }

  void finish(uint64_t end) {
    showBit(end);
    if (!inFrame_) return;
    error(frameFrom_, end, NativeMdio::kClassIncompleteFrame);
    if (headerPut_) frames_.put(end - 1, end, plugin::kItemBoundary, 0, plugin::kItemDamaged);
  }

  uint64_t oldestOpen() const {
    const uint64_t result = inFrame_ ? frameFrom_ : ones_ > 0 ? preambleFrom() : UINT64_MAX;
    return showBits_ && bitAt_ != 0 ? (std::min)(bitAt_, result) : result;
  }

 private:
  uint64_t preambleFrom() const {
    return recentOnes_[ones_ > NativeMdio::kPreambleBits ? ones_ % NativeMdio::kPreambleBits : 0];
  }

  void showBit(uint64_t end) {
    if (showBits_ && bitAt_ != 0) out_.emit(bitAt_, end, NativeMdio::kRowBits, NativeMdio::kClassBit, bit_ ? 1 : 0);
  }
  void field(uint64_t from, uint64_t end, uint32_t cls, uint64_t value) {
    out_.emit(from, end, NativeMdio::kRowFields, cls, value);
  }
  void error(uint64_t from, uint64_t end, uint32_t cls, uint64_t value = 0) {
    out_.emit(from, end, NativeMdio::kRowErrors, cls, value);
  }
  void text(uint64_t from, uint64_t end, uint32_t row, uint32_t cls, std::string_view words) {
    out_.emitBytes(from, end, row, cls, std::span(reinterpret_cast<const uint8_t*>(words.data()), words.size()));
  }

  void loseSync() {
    ones_ = 0;
    if (!synced_) return;
    synced_ = false;
    addresses_.fill(std::nullopt);
  }

  void idleBit(uint64_t at, bool bit) {
    if (bit) {
      recentOnes_[ones_ % NativeMdio::kPreambleBits] = at;
      ++ones_;
      return;
    }
    if (ones_ < (synced_ ? 1u : NativeMdio::kPreambleBits)) return loseSync();
    text(preambleFrom(), at, NativeMdio::kRowFields, NativeMdio::kClassPreamble,
         std::format("{} {}", display_text::withThousands(ones_), ones_ == 1 ? "bit" : "bits"));
    ones_ = 0;
    synced_ = true;
    inFrame_ = true;
    headerPut_ = false;
    frameFrom_ = at;
    count_ = 0;
    collected_ = 0;
    frameBit(at, bit);
  }

  uint32_t takeField() { return std::exchange(collected_, 0); }

  void frameBit(uint64_t at, bool bit) {
    const uint32_t index = count_++;
    if (index == 0 || index == 2 || index == 4 || index == 9 || index == 14 || index == 16) {
      fieldFrom_ = at;
    }
    collected_ = collected_ << 1 | (bit ? 1u : 0u);
    switch (index) {
      case 1: return start(at);
      case 3: return operation(at);
      case 8: return port(at);
      case 13: return target(at);
      case 15: return turnaround(at);
      case kFrameBits - 1: return data(at);
      default: return;
    }
  }

  void start(uint64_t at) {
    const uint32_t value = takeField();
    clause45_ = value == 0;
    field(fieldFrom_, at + 1, NativeMdio::kClassStart, value);
  }

  void operation(uint64_t at) {
    op_ = takeField();
    if (!clause45_ && (op_ == 0 || op_ == 3)) {
      field(fieldFrom_, at + 1, NativeMdio::kClassWrongOperation, op_);
      error(fieldFrom_, at + 1, NativeMdio::kClassWrongOperation, op_);
      inFrame_ = false;
      return loseSync();
    }
    constexpr std::array<uint32_t, 4> kOf45{NativeMdio::kClassAddress, NativeMdio::kClassWrite,
                                            NativeMdio::kClassReadIncrement, NativeMdio::kClassRead};
    const uint32_t of22 = op_ == 2 ? NativeMdio::kClassRead : NativeMdio::kClassWrite;
    field(fieldFrom_, at + 1, clause45_ ? kOf45[op_] : of22, op_);
  }

  void port(uint64_t at) {
    port_ = takeField();
    field(fieldFrom_, at + 1, clause45_ ? NativeMdio::kClassPort : NativeMdio::kClassPhy, port_);
  }

  void target(uint64_t at) {
    register_ = takeField();
    field(fieldFrom_, at + 1, clause45_ ? NativeMdio::kClassDevice : NativeMdio::kClassRegister, register_);
    const uint64_t header = (clause45_ ? 1u << 12 : 0u) | op_ << 10 | port_ << 5 | register_;
    frames_.put(frameFrom_, at + 1, plugin::kItemBegin, header);
    headerPut_ = true;
  }

  bool reads() const { return (op_ & 2u) != 0; }

  void turnaround(uint64_t at) {
    turnaround_ = takeField();
    field(fieldFrom_, at + 1, NativeMdio::kClassTurnaround, turnaround_);
    turnaroundFrom_ = fieldFrom_;
    constexpr uint32_t kDrivenByStation = 2;
    if (reads() || turnaround_ == kDrivenByStation) return;
    error(turnaroundFrom_, at + 1, NativeMdio::kClassWrongTurnaround, turnaround_);
    damaged(at);
    inFrame_ = false;
    loseSync();
  }

  void damaged(uint64_t at) { frames_.put(at, at + 1, plugin::kItemBoundary, 0, plugin::kItemDamaged); }

  std::string frameName() const {
    if (!clause45_) {
      const std::string_view verb = reads() ? "Read" : "Write";
      return register_ < kRegisterNames.size()
                 ? std::format("{} PHY {} {}", verb, port_, kRegisterNames[register_])
                 : std::format("{} PHY {} register {}", verb, port_, register_);
    }
    constexpr std::array<std::string_view, 4> kVerbs{"Address", "Write", "Read and increment", "Read"};
    std::string name = std::format("{} port {} device {}", kVerbs[op_], port_, register_);
    if (const std::string_view device = deviceName(register_); !device.empty()) name += std::format(" ({})", device);
    const std::optional<uint16_t>& address = addresses_[port_ * kDevices + register_];
    if (op_ != 0 && address) name += std::format(" register 0x{:04X}", *address);
    return name;
  }

  void data(uint64_t at) {
    const uint32_t value = takeField();
    inFrame_ = false;
    const bool silent = reads() && (turnaround_ & 1u) != 0;
    if (silent && value != 0xFFFF) {
      error(turnaroundFrom_, at + 1, NativeMdio::kClassWrongTurnaround, turnaround_);
      damaged(at);
      return loseSync();
    }
    if (silent) {
      error(turnaroundFrom_, at + 1, NativeMdio::kClassNoAnswer);
      text(frameFrom_, at + 1, NativeMdio::kRowFrames, NativeMdio::kClassFrame,
           std::format("{}: no answer", frameName()));
      return damaged(at);
    }
    const bool isAddress = clause45_ && op_ == 0;
    field(fieldFrom_, at + 1, isAddress ? NativeMdio::kClassRegisterAddress : NativeMdio::kClassData, value);
    text(frameFrom_, at + 1, NativeMdio::kRowFrames, NativeMdio::kClassFrame,
         std::format("{}: 0x{:04X}", frameName(), value));
    frames_.put(fieldFrom_, at + 1, plugin::kItemData, value);
    frames_.put(at, at + 1, plugin::kItemBoundary);
    if (!clause45_) return;
    std::optional<uint16_t>& address = addresses_[port_ * kDevices + register_];
    if (isAddress) address = static_cast<uint16_t>(value);
    constexpr uint32_t kReadAndIncrement = 2;
    if (op_ == kReadAndIncrement && address && *address < 0xFFFF) ++*address;
  }

  plugin::Annotations& out_;
  plugin::StreamWriter frames_;
  bool showBits_;

  uint64_t bitAt_ = 0;
  bool bit_ = false;

  std::array<uint64_t, NativeMdio::kPreambleBits> recentOnes_{};
  uint64_t ones_ = 0;
  bool synced_ = false;
  std::array<std::optional<uint16_t>, kDevices * kDevices> addresses_{};

  bool inFrame_ = false;
  bool headerPut_ = false;
  uint64_t frameFrom_ = 0;
  uint64_t fieldFrom_ = 0;
  uint64_t turnaroundFrom_ = 0;
  uint32_t count_ = 0;
  uint32_t collected_ = 0;
  bool clause45_ = false;
  uint32_t op_ = 0;
  uint32_t port_ = 0;
  uint32_t register_ = 0;
  uint32_t turnaround_ = 0;
};

}

std::expected<void, std::string> NativeMdio::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                    plugin::Annotations& out) {
  const auto mdc = job.channel("mdc");
  const auto mdio = job.channel("mdio");
  if (!mdc || !mdio) return std::unexpected("MDIO needs both MDC and MDIO");
  const auto frames = out.output(job, "frames");
  if (!frames) return std::unexpected(frames.error());
  MdioJob decoding(out, *frames, job.option("show_bits") == "yes");
  auto oldestOpen = [&decoding] { return decoding.oldestOpen(); };
  input.onProgress(oldestOpen);

  const std::array<plugin::WatchedLine, 2> lines{{{*mdc, plugin::Edge::rising}, {*mdio, plugin::Edge::any}}};
  const auto end = plugin::forEachChange(
      input, lines, std::array<uint32_t, 0>{}, [](uint32_t) { return true; },
      [&decoding](const auto& c) {
        // WHY: PHY changes MDIO after rising edge, so level after edge can already be next bit.
        if (c.changed(0)) decoding.clock(c.at(), c.before(1));
        return true;
      });
  if (end) decoding.finish(*end);
  return {};
}

}
