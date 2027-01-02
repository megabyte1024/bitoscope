/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string_view>
#include <vector>

#include "bitoscope_decoder_cpp.h"
#include "usb_packet.h"
#include "usb_request_text.h"

namespace bitoscope::decoders_lowlevel {

struct UsbTransaction {
  UsbPid token = UsbPid::in;
  uint32_t address = 0;
  uint32_t endpoint = 0;
  std::optional<UsbPid> data{};
  std::vector<uint8_t> payload{};
  std::vector<UsbSpan> payloadAt{};
  std::optional<UsbPid> reply{};
  UsbSpan at{};
};

class UsbRequests {
 public:
  explicit UsbRequests(plugin::Annotations& out) : out_(out) {}

  void transaction(const UsbTransaction& t);
  void clear() { controls_.clear(); }

 private:
  struct Control {
    UsbSetup setup{};
    UsbPid expected = UsbPid::data1;
    size_t received = 0;
    std::vector<uint8_t> descriptor{};
    bool descriptorBroken = false;
  };

  void begin(const UsbTransaction& t);
  void data(Control& control, const UsbTransaction& t);
  void describe(Control& control, const UsbTransaction& t, size_t count);
  void show(UsbSpan at, uint32_t cls, std::string_view text);

  plugin::Annotations& out_;
  std::map<uint32_t, Control> controls_;
};

}
