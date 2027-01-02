/*
 * SPDX-License-Identifier: MIT
 */

#include "usb_transactions.h"

#include <algorithm>
#include <format>
#include <string>
#include <string_view>

#include "native_usb.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kTurnaroundBits = 18;

bool asks(UsbPid pid) { return usbIsToken(pid) && pid != UsbPid::sof; }

std::string textOf(const UsbTransaction& t, bool damaged) {
  std::string text = std::format("{} {}.{}", usbPidName(t.token), t.address, t.endpoint);
  std::string_view separator = ": ";
  const auto add = [&](std::string_view part) {
    text += std::format("{}{}", separator, part);
    separator = ", ";
  };
  if (t.data) add(usbHexBytes(t.payload));
  if (t.reply) add(usbPidName(*t.reply));
  if (damaged) add("damaged packet");
  if (t.data && !t.reply && !damaged) add("no handshake");
  if (!t.data && !t.reply && !damaged) add(t.token == UsbPid::in || t.token == UsbPid::ping ? "no answer" : "no data");
  return text;
}

}

std::optional<uint64_t> UsbTransactions::openBegin() const {
  if (!open_) return std::nullopt;
  return open_->transaction.at.begin;
}

bool UsbTransactions::timedOut(uint64_t at) const {
  const uint64_t bits = open_->low ? kUsbLowBitsPerKilosecond : kUsbFullBitsPerKilosecond;
  const uint64_t last = (std::max)(open_->transaction.at.end, open_->heard);
  return at > last && at - last > kTurnaroundBits * rate_ / bits;
}

void UsbTransactions::packet(const UsbPacket& packet) {
  if (open_ && timedOut(packet.begin)) close();
  if (!packet.pid || packet.damaged) {
    if (open_ && packet.pid && usbIsToken(*packet.pid)) return close();
    if (!open_) return;
    open_->damaged = true;
    open_->transaction.at.end = packet.end;
    return close();
  }
  if (usbIsToken(*packet.pid)) {
    if (open_) close();
    if (!asks(*packet.pid)) return;
    open_ = Open{.transaction = {.token = *packet.pid,
                                 .address = packet.address,
                                 .endpoint = packet.endpoint,
                                 .at = {packet.begin, packet.end}},
                 .low = packet.low};
    return;
  }
  if (open_) answer(packet);
}

void UsbTransactions::answer(const UsbPacket& packet) {
  UsbTransaction& t = open_->transaction;
  const UsbPid pid = *packet.pid;
  if (pid == UsbPid::pre) {
    open_->heard = packet.end;
  } else if (usbIsData(pid)) {
    if (t.data || t.token == UsbPid::ping) return close();
    t.data = pid;
    t.payload = packet.payload;
    t.payloadAt = packet.payloadAt;
    t.at.end = packet.end;
  } else {
    const bool refusal = pid == UsbPid::nak || pid == UsbPid::stall;
    const bool fits = t.token == UsbPid::in ? (t.data ? pid == UsbPid::ack : refusal)
                                            : (t.token == UsbPid::ping ? !t.data : t.data.has_value());
    if (fits) {
      t.reply = pid;
      t.at.end = packet.end;
    }
    close();
  }
}

void UsbTransactions::close() {
  const UsbTransaction& t = open_->transaction;
  const std::string text = textOf(t, open_->damaged);
  out_.emitBytes(t.at.begin, t.at.end, NativeUsb::kRowTransactions, NativeUsb::kClassTransaction,
                 {reinterpret_cast<const uint8_t*>(text.data()), text.size()});
  if (!open_->damaged) requests_.transaction(t);
  open_.reset();
}

void UsbTransactions::quietUntil(uint64_t reached) {
  if (open_ && timedOut(reached)) close();
}

void UsbTransactions::finish(uint64_t silentUpTo) {
  quietUntil(silentUpTo);
  open_.reset();
}

void UsbTransactions::reset() {
  if (open_) close();
  requests_.clear();
}

}
