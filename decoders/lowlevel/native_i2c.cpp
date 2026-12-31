/*
 * SPDX-License-Identifier: MIT
 */

#include "native_i2c.h"

#include <array>
#include <cstdint>

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::RowRule;
using plugin::ValueFormat;

DecoderDeclaration NativeI2c::declaration() const {
  DecoderDeclaration d;
  d.name = "i2c";
  d.display = "I\xC2\xB2" "C";
  d.version = "0.6.0";
  d.channels = {{.name = "scl", .description = "clock", .display = "SCL"},
                {.name = "sda", .description = "data", .display = "SDA"}};
  d.unsupportedOptions = {"address_format"};
  d.options = {
      {.name = "show_bits",
       .description = "one annotation per data bit",
       .defaultValue = "yes",
       .allowedValues = {"yes", "no"},
       .display = "Show bits"},
  };
  d.classes = {
      {.id = kClassAddressWrite,
       .name = "Address write",
       .format = ValueFormat::address7,
       .role = AnnotationRole::address, .rows = {kRowBytes}},
      {.id = kClassAddressRead,
       .name = "Address read",
       .format = ValueFormat::address7,
       .role = AnnotationRole::address, .rows = {kRowBytes}},
      {.id = kClassDataWrite,
       .name = "Data write",
       .format = ValueFormat::hex,
       .hexDigits = 2,
       .role = AnnotationRole::data, .rows = {kRowBytes}},
      {.id = kClassDataRead,
       .name = "Data read",
       .format = ValueFormat::hex,
       .hexDigits = 2,
       .role = AnnotationRole::data, .rows = {kRowBytes}},
      {.id = kClassAck, .name = "ACK", .role = AnnotationRole::ok, .rows = {kRowAck}},
      {.id = kClassNack, .name = "NACK", .role = AnnotationRole::error, .rows = {kRowAck}},
      {.id = kClassStart, .name = "Start", .role = AnnotationRole::start, .rows = {kRowMarkers}},
      {.id = kClassStartRepeat, .name = "Start repeat", .role = AnnotationRole::start, .rows = {kRowMarkers}},
      {.id = kClassStop, .name = "Stop", .role = AnnotationRole::stop, .rows = {kRowMarkers}},
      {.id = kClassIncompleteByte, .name = "Incomplete byte", .role = AnnotationRole::error, .rows = {kRowErrors}},
      {.id = kClassBit, .format = ValueFormat::decimal, .role = AnnotationRole::bit, .rows = {kRowBits}},
  };
  d.rows = {
      {kRowBits, "Bits"}, {kRowBytes, "Bytes"}, {kRowAck, "ACK"}, {kRowMarkers, "Markers"}, {kRowErrors, "Errors"}};
  d.rowSources = {{.row = kRowBits,
                   .cls = kClassBit,
                   .sourceRow = kRowBytes,
                   .sourceClasses = {kClassAddressWrite, kClassAddressRead, kClassDataWrite, kClassDataRead},
                   .enableOption = "show_bits",
                   .rule = RowRule::clockEdges,
                   .edges = {.clockChannel = "scl", .dataChannel = "sda", .count = 8}}};
  return d;
}

namespace {

class I2cJob {
 public:
  explicit I2cJob(plugin::Annotations& out) : out_(out) {}

  void change(uint64_t at, bool scl_was, bool sda_was, bool scl_now, bool sda_now) {
    const bool bothFell = scl_was && sda_was && !scl_now && !sda_now;
    if (clocked_ && !scl_now) takeBit(at);
    if ((scl_was && scl_now) || (bothFell && idleSinceStop_)) {
      condition(at, sda_was);
    } else if (scl_now && inTransfer_) {
      clocked_ = true;
      clockedAt_ = at;
      clockedLevel_ = sda_now;
    }
    if (!scl_now || !sda_now) idleSinceStop_ = false;
  }

  void finish(uint64_t end) {
    const bool insideByteOrAck = bits_ > 0;
    if (clocked_ && insideByteOrAck) takeBit(end);
    cutByte(end);
  }

  uint64_t oldestOpen() const {
    if (insideByte()) return byteBegin_;
    return clocked_ ? clockedAt_ : UINT64_MAX;
  }

 private:
  bool insideByte() const { return bits_ > 0 && bits_ < 8; }

  void condition(uint64_t at, bool start) {
    clocked_ = false;
    cutByte(at);
    uint32_t cls = NativeI2c::kClassStop;
    if (start) cls = inTransfer_ ? NativeI2c::kClassStartRepeat : NativeI2c::kClassStart;
    inTransfer_ = start;
    idleSinceStop_ = !start;
    addressNext_ = start;
    out_.emit(at, at + 1, NativeI2c::kRowMarkers, cls, 0);
  }

  void takeBit(uint64_t end) {
    clocked_ = false;
    if (bits_ == 8) {
      out_.emit(clockedAt_, end, NativeI2c::kRowAck, clockedLevel_ ? NativeI2c::kClassNack : NativeI2c::kClassAck, 0);
      bits_ = 0;
      return;
    }
    if (bits_ == 0) {
      byteBegin_ = clockedAt_;
      value_ = 0;
    }
    value_ = (value_ << 1) | (clockedLevel_ ? 1u : 0u);
    if (++bits_ == 8) emitByte(end);
  }

  void emitByte(uint64_t end) {
    if (addressNext_) {
      addressNext_ = false;
      reading_ = (value_ & 1u) != 0;
      out_.emit(byteBegin_, end, NativeI2c::kRowBytes,
                reading_ ? NativeI2c::kClassAddressRead : NativeI2c::kClassAddressWrite, value_ >> 1);
    } else {
      out_.emit(byteBegin_, end, NativeI2c::kRowBytes,
                reading_ ? NativeI2c::kClassDataRead : NativeI2c::kClassDataWrite, value_);
    }
  }

  void cutByte(uint64_t end) {
    if (insideByte()) {
      out_.emit(byteBegin_, end, NativeI2c::kRowErrors, NativeI2c::kClassIncompleteByte, 0);
    }
    bits_ = 0;
  }

  plugin::Annotations& out_;

  bool inTransfer_ = false;
  bool idleSinceStop_ = false;
  bool addressNext_ = false;
  bool reading_ = false;
  uint32_t bits_ = 0;
  uint32_t value_ = 0;
  uint64_t byteBegin_ = 0;

  bool clocked_ = false;
  bool clockedLevel_ = false;
  uint64_t clockedAt_ = 0;
};

}

std::expected<void, std::string> NativeI2c::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                   plugin::Annotations& out) {
  const auto scl = job.channel("scl");
  const auto sda = job.channel("sda");
  if (!scl || !sda) return std::unexpected("I\xC2\xB2" "C needs both SCL and SDA");
  I2cJob i2c(out);
  auto oldestOpen = [&i2c] { return i2c.oldestOpen(); };
  input.onProgress(oldestOpen);

  const std::array<plugin::WatchedLine, 2> lines{{{*scl, plugin::Edge::any}, {*sda, plugin::Edge::any}}};
  const auto end = plugin::forEachChange(
      input, lines, std::array<uint32_t, 0>{}, [](uint32_t) { return true; },
      [&i2c](const auto& c) {
        i2c.change(c.at(), c.before(0), c.before(1), c.after(0), c.after(1));
        return true;
      });
  if (end) i2c.finish(*end);
  return {};
}

}
