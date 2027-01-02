/*
 * SPDX-License-Identifier: MIT
 */

#include "usb_requests.h"

#include <algorithm>
#include <format>

#include "native_usb.h"

namespace bitoscope::decoders_lowlevel {

namespace {

using U = NativeUsb;

uint32_t pipeOf(const UsbTransaction& t) { return t.address << 4 | t.endpoint; }

}

void UsbRequests::show(UsbSpan at, uint32_t cls, std::string_view text) {
  out_.emitBytes(at.begin, at.end, U::kRowRequests, cls, {reinterpret_cast<const uint8_t*>(text.data()), text.size()});
}

void UsbRequests::begin(const UsbTransaction& t) {
  controls_.erase(pipeOf(t));
  if (t.data != UsbPid::data0 || t.payload.size() != 8 || t.reply != UsbPid::ack) return;
  Control control;
  std::ranges::copy(t.payload, control.setup.begin());
  show(t.at, U::kClassRequest, std::format("{}.{}: {}", t.address, t.endpoint, usbRequestText(control.setup)));
  controls_.emplace(pipeOf(t), std::move(control));
}

void UsbRequests::transaction(const UsbTransaction& t) {
  if (t.token == UsbPid::setup) return begin(t);
  const auto found = controls_.find(pipeOf(t));
  if (found == controls_.end() || (t.token != UsbPid::in && t.token != UsbPid::out)) return;
  Control& control = found->second;
  if (t.reply == UsbPid::stall) {
    out_.emit(t.at.begin, t.at.end, U::kRowRequests, U::kClassStalled, 0);
    controls_.erase(found);
    return;
  }
  if (t.reply != UsbPid::ack || !t.data) return;
  const bool dataStage = usbLengthOf(control.setup) != 0;
  if (dataStage && (t.token == UsbPid::in) == usbReadsToHost(control.setup)) return data(control, t);
  const bool status = t.payload.empty() && (dataStage || t.token == UsbPid::in);
  if (!status) return;
  if (control.descriptor.size() >= 2) {
    show(t.at, U::kClassDescriptor, usbDescriptorText(control.descriptor, control.setup[2]));
  } else {
    out_.emit(t.at.begin, t.at.end, U::kRowRequests, U::kClassDone, 0);
  }
  controls_.erase(found);
}

void UsbRequests::data(Control& control, const UsbTransaction& t) {
  if (t.data != control.expected) return;
  control.expected = control.expected == UsbPid::data1 ? UsbPid::data0 : UsbPid::data1;
  const size_t length = usbLengthOf(control.setup);
  const size_t count = (std::min)(t.payload.size(), length - (std::min)(length, control.received));
  control.received += count;
  if (usbHasDescriptors(control.setup)) describe(control, t, count);
}

void UsbRequests::describe(Control& control, const UsbTransaction& t, size_t count) {
  std::vector<uint8_t>& bytes = control.descriptor;
  size_t first = 0;
  const auto tell = [&](size_t last) {
    show({t.payloadAt[first].begin, t.payloadAt[last].end}, U::kClassDescriptor,
         usbDescriptorText(bytes, control.setup[2]));
    bytes.clear();
  };
  for (size_t i = 0; i < count && !control.descriptorBroken; ++i) {
    if (bytes.empty()) first = i;
    bytes.push_back(t.payload[i]);
    if (bytes[0] < 2) {
      control.descriptorBroken = true;
      bytes.clear();
    } else if (bytes.size() == bytes[0]) {
      tell(i);
    }
  }
  if (control.received >= usbLengthOf(control.setup) && bytes.size() >= 2 && count > 0) tell(count - 1);
}

}
