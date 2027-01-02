/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

inline constexpr uint64_t kUsbFullBitsPerKilosecond = 12'000'000'000;
inline constexpr uint64_t kUsbLowBitsPerKilosecond = 1'500'000'000;

enum class UsbPid : uint8_t {
  reserved = 0,
  out = 1,
  ack = 2,
  data0 = 3,
  ping = 4,
  sof = 5,
  nyet = 6,
  data2 = 7,
  split = 8,
  in = 9,
  nak = 10,
  data1 = 11,
  pre = 12,
  setup = 13,
  stall = 14,
  mdata = 15,
};

bool usbIsToken(UsbPid pid);
bool usbIsData(UsbPid pid);
std::string_view usbPidName(UsbPid pid);
std::string usbByteCount(size_t count);
std::string usbHexBytes(std::span<const uint8_t> bytes);

struct UsbSpan {
  uint64_t begin = 0;
  uint64_t end = 0;
};

struct UsbPacket {
  uint64_t begin = 0;
  uint64_t end = 0;
  bool low = false;
  bool damaged = false;
  std::optional<UsbPid> pid{};
  uint32_t address = 0;
  uint32_t endpoint = 0;
  std::vector<uint8_t> payload{};
  std::vector<UsbSpan> payloadAt{};
};

class UsbPacketReader {
 public:
  UsbPacketReader(plugin::Annotations& out, plugin::StreamWriter packets, uint64_t rateMilliHz, bool showBits)
      : out_(out), packets_(packets), rate_(rateMilliHz), showBits_(showBits) {}

  void start(uint64_t at, bool lowBus, bool mayBeLow);
  bool open() const { return open_; }
  uint64_t begin() const { return begin_; }
  bool rateKnown() const { return rateKnown_; }
  bool lowRate() const { return low_; }

  std::optional<UsbPacket> transition(uint64_t at);
  std::optional<UsbPacket> quietUntil(uint64_t reached);
  std::optional<UsbPacket> endOfPacket(uint64_t se0Begin, uint64_t se0End, bool idleAfter);
  void abandon() { open_ = false; }
  void cut(uint64_t samples);

 private:
  struct Bit {
    UsbSpan at{};
    uint8_t value = 0;
  };

  uint64_t bitsPerKilosecond() const { return low_ ? kUsbLowBitsPerKilosecond : kUsbFullBitsPerKilosecond; }
  int64_t positionOf(uint64_t sample) const;
  uint64_t bitsUntil(uint64_t sample) const;
  uint64_t nominal(uint64_t bit) const { return runStart_ + bit * rate_ / bitsPerKilosecond(); }
  bool take(uint8_t value, UsbSpan at);
  std::optional<UsbPacket> takeRun(uint64_t to, uint64_t count);
  std::optional<UsbPacket> stuffingError();
  std::optional<UsbPacket> finishPreamble();

  std::vector<uint8_t> bytes() const;
  std::optional<UsbPid> checkedPid() const;
  UsbSpan bits(size_t first, size_t last) const { return {bits_[first].at.begin, bits_[last].at.end}; }
  void field(size_t first, size_t last, uint32_t cls, uint64_t value);
  void error(UsbSpan at, uint32_t cls);
  void text(UsbSpan at, uint32_t row, uint32_t cls, std::string_view shown);
  void showBitsAndSync();
  void showPid();
  void showContent(UsbPacket& packet, const std::vector<uint8_t>& all);
  void putItems(const UsbPacket& packet, UsbSpan boundary);

  plugin::Annotations& out_;
  plugin::StreamWriter packets_;
  uint64_t rate_;
  bool showBits_;

  bool open_ = false;
  bool lowBus_ = false;
  bool mayBeLow_ = false;
  bool low_ = false;
  bool rateKnown_ = false;
  bool stuffed_ = false;
  uint32_t ones_ = 0;
  uint64_t begin_ = 0;
  uint64_t runStart_ = 0;
  int64_t clock_ = 0;
  std::vector<Bit> bits_;
};

}
