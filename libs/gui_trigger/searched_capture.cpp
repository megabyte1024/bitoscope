/*
 * SPDX-License-Identifier: MIT
 */

#include "searched_capture.h"

namespace bitoscope::gui_trigger {

CaptureKey::CaptureKey(const SearchedCapture& capture)
    : data_(capture.data),
      firstSample_(capture.firstSample),
      samples_(capture.samples),
      channels_(capture.channels),
      rateMilliHz_(capture.rateMilliHz) {}

bool CaptureKey::isOf(const SearchedCapture& capture) const {
  return !data_.expired() && !data_.owner_before(capture.data) && !capture.data.owner_before(data_) &&
         firstSample_ == capture.firstSample && samples_ == capture.samples && channels_ == capture.channels &&
         rateMilliHz_ == capture.rateMilliHz;
}

}
