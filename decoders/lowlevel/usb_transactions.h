/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>

#include "bitoscope_decoder_cpp.h"
#include "usb_packet.h"
#include "usb_requests.h"

namespace bitoscope::decoders_lowlevel {

class UsbTransactions {
 public:
  UsbTransactions(plugin::Annotations& out, uint64_t rateMilliHz) : out_(out), requests_(out), rate_(rateMilliHz) {}

  void packet(const UsbPacket& packet);
  void quietUntil(uint64_t reached);
  void finish(uint64_t silentUpTo);
  void reset();
  std::optional<uint64_t> openBegin() const;

 private:
  struct Open {
    UsbTransaction transaction{};
    bool low = false;
    bool damaged = false;
    uint64_t heard = 0;
  };

  bool timedOut(uint64_t at) const;
  void answer(const UsbPacket& packet);
  void close();

  plugin::Annotations& out_;
  UsbRequests requests_;
  uint64_t rate_;
  std::optional<Open> open_;
};

}
