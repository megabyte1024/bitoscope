/*
 * SPDX-License-Identifier: MIT
 */

#include "usb_lines.h"

namespace bitoscope::decoders_lowlevel {

void UsbLines::start(UsbState state) {
  if (usbDifferential(state)) {
    level_ = state;
  } else {
    pending_ = UsbSingleEnded{.state = state};
  }
}

UsbEvent UsbLines::change(uint64_t at, UsbState state, uint64_t artifactSamples) {
  UsbEvent event;
  if (!usbDifferential(state)) {
    if (!pending_) {
      pending_ = UsbSingleEnded{.state = state, .begin = at, .before = level_};
    } else if (at - pending_->begin <= artifactSamples) {
      pending_->state = state;
    } else {
      event.singleEnded = *pending_;
      event.singleEnded->end = at;
      event.singleEnded->after = pending_->before.value_or(UsbState::plus);
      pending_ = UsbSingleEnded{.state = state, .begin = at, .before = level_};
    }
    return event;
  }
  if (!pending_) {
    if (level_ != state) event.transition = at;
  } else if (at - pending_->begin > artifactSamples) {
    event.singleEnded = *pending_;
    event.singleEnded->end = at;
    event.singleEnded->after = state;
  } else if (pending_->before && pending_->before != state) {
    // WHY: Lines that change one after other cross halfway; taking either one would shift clock by skew.
    event.transition = pending_->begin + (at - pending_->begin) / 2;
  }
  pending_.reset();
  level_ = state;
  return event;
}

}
