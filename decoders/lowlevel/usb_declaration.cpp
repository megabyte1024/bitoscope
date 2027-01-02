/*
 * SPDX-License-Identifier: MIT
 */

#include <string>
#include <string_view>
#include <utility>

#include "native_usb.h"
#include "usb_packet.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::ValueFormat;

DecoderDeclaration NativeUsb::declaration() const {
  constexpr uint32_t kPids = 16;
  DecoderDeclaration d;
  d.name = "usb";
  d.display = "USB low and full speed";
  d.version = "0.6.0";
  d.channels = {{.name = "dp", .description = "data line D+", .display = "D+"},
                {.name = "dm", .description = "data line D-", .display = "D-"}};
  d.options = {
      {.name = "speed",
       .description = "speed of bus, auto takes it from packets and from line that idles high",
       .defaultValue = "auto",
       .allowedValues = {{"auto", "Auto"}, {"low", "Low, 1.5 Mbit/s"}, {"full", "Full, 12 Mbit/s"}},
       .display = "Speed"},
      {.name = "show_bits",
       .description = "show every bit",
       .defaultValue = "yes",
       .allowedValues = {"yes", "no"},
       .display = "Show bits"},
  };
  const auto add = [&d](uint32_t id, std::string_view name, AnnotationRole role, uint32_t row,
                        ValueFormat format = ValueFormat::none, uint32_t digits = 0) {
    d.classes.push_back({.id = id, .name = std::string(name), .format = format, .hexDigits = digits, .role = role, .rows = {row}});
  };
  add(kClassBit, "", AnnotationRole::bit, kRowBits, ValueFormat::decimal);
  add(kClassSync, "Sync", AnnotationRole::start, kRowFields);
  add(kClassAddress, "Address", AnnotationRole::address, kRowFields, ValueFormat::decimal);
  add(kClassEndpoint, "Endpoint", AnnotationRole::address, kRowFields, ValueFormat::decimal);
  add(kClassFrame, "Frame", AnnotationRole::data, kRowFields, ValueFormat::decimal);
  add(kClassByte, "Data", AnnotationRole::data, kRowFields, ValueFormat::hex, 2);
  add(kClassCrc5, "CRC5", AnnotationRole::control, kRowFields, ValueFormat::hex, 2);
  add(kClassCrc16, "CRC16", AnnotationRole::control, kRowFields, ValueFormat::hex, 4);
  add(kClassEndOfPacket, "End of packet", AnnotationRole::stop, kRowFields);
  add(kClassPacket, "", AnnotationRole::data, kRowPackets, ValueFormat::text);
  add(kClassTransaction, "", AnnotationRole::data, kRowTransactions, ValueFormat::text);
  add(kClassRequest, "", AnnotationRole::control, kRowRequests, ValueFormat::text);
  add(kClassDescriptor, "", AnnotationRole::data, kRowRequests, ValueFormat::text);
  add(kClassDone, "Done", AnnotationRole::ok, kRowRequests);
  add(kClassStalled, "Stalled", AnnotationRole::error, kRowRequests);
  add(kClassReset, "Reset", AnnotationRole::control, kRowBus);
  add(kClassSuspend, "Suspend", AnnotationRole::info, kRowBus);
  add(kClassResume, "Resume", AnnotationRole::control, kRowBus);
  add(kClassKeepAlive, "Keep alive", AnnotationRole::info, kRowBus);
  add(kClassWrongCrc5, "Wrong CRC5", AnnotationRole::error, kRowErrors);
  add(kClassWrongCrc16, "Wrong CRC16", AnnotationRole::error, kRowErrors);
  add(kClassStuffingError, "Stuffing error", AnnotationRole::error, kRowErrors);
  add(kClassWrongPidCheck, "Wrong PID check", AnnotationRole::error, kRowErrors);
  add(kClassReservedPid, "Reserved PID", AnnotationRole::error, kRowErrors);
  add(kClassWrongLength, "Wrong length", AnnotationRole::error, kRowErrors);
  add(kClassIncompleteByte, "Incomplete byte", AnnotationRole::error, kRowErrors);
  add(kClassWrongEndOfPacket, "Wrong end of packet", AnnotationRole::error, kRowErrors);
  add(kClassPacketCut, "Packet cut", AnnotationRole::error, kRowErrors);
  add(kClassSe1, "SE1", AnnotationRole::error, kRowErrors);
  for (uint32_t pid = 1; pid < kPids; ++pid) {
    add(kClassPid + pid, usbPidName(static_cast<UsbPid>(pid)), AnnotationRole::control, kRowFields);
  }
  d.rows = {{kRowBits, "Bits"},         {kRowFields, "Fields"},     {kRowPackets, "Packets"},
            {kRowTransactions, "Transactions"}, {kRowRequests, "Requests"}, {kRowBus, "Bus"},
            {kRowErrors, "Errors"}};
  d.outputs = {{.name = "packets",
                .description = "packets from PID to CRC, value at begin is PID byte",
                .type = plugin::StreamType::packets,
                .width = 8,
                .display = "Packets",
                .carries = "usb"}};
  return d;
}

}
