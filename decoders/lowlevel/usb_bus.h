/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>

#include "bitoscope_decoder_cpp.h"
#include "usb_lines.h"
#include "usb_packet.h"
#include "usb_speed.h"
#include "usb_transactions.h"

namespace bitoscope::decoders_lowlevel {

struct UsbBusSetup {
  uint64_t rateMilliHz = 0;
  std::optional<bool> lowBus{};
  bool showBits = true;
};

class UsbBus {
 public:
  UsbBus(const UsbBusSetup& setup, plugin::Annotations& out, plugin::StreamWriter packets)
      : setup_(setup),
        out_(out),
        reader_(out, packets, setup.rateMilliHz, setup.showBits),
        search_(setup.rateMilliHz),
        transactions_(out, setup.rateMilliHz),
        lowBus_(setup.lowBus) {}
  UsbBus(const UsbBus&) = delete;
  UsbBus& operator=(const UsbBus&) = delete;

  void start(UsbState state);
  void change(uint64_t at, UsbState state);
  uint64_t oldestOpenAt(uint64_t position);
  void finish(uint64_t samples);

 private:
  uint64_t samplesOf(uint64_t bits, uint64_t bitsPerKilosecond) const;
  uint64_t samplesOfMicroseconds(uint64_t microseconds) const;
  uint64_t artifactSamples(UsbState next) const;
  bool isIdle(UsbState state) const { return lowBus_ && state == (*lowBus_ ? UsbState::minus : UsbState::plus); }
  bool isResume(UsbState state) const { return lowBus_ && state == (*lowBus_ ? UsbState::plus : UsbState::minus); }

  void transition(uint64_t at);
  void beginPacket(uint64_t at, UsbState state);
  void findSpeed(uint64_t at, UsbState state);
  void singleEnded(const UsbSingleEnded& span);
  void shortSe0(const UsbSingleEnded& span);
  void busReset(uint64_t begin, uint64_t end);
  void singleEndedOne(uint64_t begin, uint64_t end);
  void watchLevel(uint64_t reached);
  void closeLevel(uint64_t at);
  void take(const std::optional<UsbPacket>& packet);
  void mark(uint64_t begin, uint64_t end, uint32_t cls);

  UsbBusSetup setup_;
  plugin::Annotations& out_;
  UsbLines lines_;
  UsbPacketReader reader_;
  UsbSyncSearch search_;
  UsbTransactions transactions_;
  std::optional<bool> lowBus_;

  UsbState level_ = UsbState::plus;
  uint64_t levelSince_ = 0;
  bool afterSe0_ = false;
  bool afterWideSe0_ = false;
  bool afterPreamble_ = false;
  bool levelSaid_ = false;
  std::optional<uint64_t> saidSingleEnded_;
};

}
