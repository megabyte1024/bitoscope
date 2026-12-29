/*
 * SPDX-License-Identifier: MIT
 */

#include "live_view.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace bitoscope::waveform_view {

uint64_t liveViewTotal(uint64_t arrivedSamples, uint64_t requestedSamples) {
  return (std::max)(arrivedSamples, requestedSamples);
}

CarriedView carriedViewOf(const Viewport& viewport, uint64_t requestedSamples) {
  return CarriedView{viewport.samplesPerPixel(),
                     viewport.sampleToPixel(static_cast<double>(viewport.timeOriginSample())), requestedSamples,
                     viewport.sampleRateMilliHz(), viewport.widthPixels()};
}

bool viewForCapture(Viewport& viewport, const std::optional<CarriedView>& carried, uint64_t requestedSamples,
                    uint64_t totalSamples) {
  if (!carried || carried->requestedSamples != requestedSamples ||
      carried->sampleRateMilliHz != viewport.sampleRateMilliHz()) {
    viewport.zoomToFit(totalSamples);
    return false;
  }
  const uint32_t width = viewport.widthPixels();
  viewport.setWidthPixels(carried->widthPixels);
  viewport.zoomTo(carried->samplesPerPixel, 0.0, totalSamples);
  const double zoom = viewport.samplesPerPixel();
  const double timeZero = static_cast<double>(viewport.timeOriginSample());
  viewport.zoomTo(zoom, carried->timeZeroPixel - timeZero / zoom, totalSamples);
  viewport.setWidthPixels(width);
  viewport.clampToLimits(totalSamples);
  return true;
}

void LiveEdge::placed(const Viewport& viewport, bool carried, uint64_t arrived) {
  follows_ = !carried;
  leftBehind(viewport, arrived);
}

bool LiveEdge::follow(Viewport& viewport, uint64_t arrived) {
  const bool sameWidth = viewport.widthPixels() == widthPixels_;
  const bool userChanged = sameWidth && (viewport.samplesPerPixel() != samplesPerPixel_ ||
                                         viewport.firstVisibleSample() != firstVisibleSample_);
  const double width = static_cast<double>(viewport.widthPixels());
  if (userChanged) {
    const double seenPixel = viewport.sampleToPixel(static_cast<double>(arrived_));
    follows_ = arrived_ != 0 && seenPixel >= 0.0 && std::round(seenPixel) <= width;
  }
  double pan = viewport.sampleToPixel(static_cast<double>(arrived)) - width;
  if (pan < 0.0) {
    const bool edgeMoved = !sameWidth && newestAtEdge_;
    pan = edgeMoved ? (std::max)(pan, (std::min)(0.0, viewport.sampleToPixel(0.0))) : 0.0;
  }
  const bool scrolls = follows_ && std::round(std::abs(pan)) >= 1.0;
  if (scrolls) viewport.panPixels(pan, (std::numeric_limits<uint64_t>::max)() / 4);
  leftBehind(viewport, arrived);
  return scrolls;
}

void LiveEdge::leftBehind(const Viewport& viewport, uint64_t arrived) {
  arrived_ = arrived;
  newestAtEdge_ = std::round(viewport.sampleToPixel(static_cast<double>(arrived))) == viewport.widthPixels();
  widthPixels_ = viewport.widthPixels();
  samplesPerPixel_ = viewport.samplesPerPixel();
  firstVisibleSample_ = viewport.firstVisibleSample();
}

uint64_t idleViewTotal(uint64_t requestedSamples) {
  return requestedSamples != 0 ? requestedSamples : kIdleViewSamples;
}

void fitIdleView(Viewport& viewport, uint64_t requestedSamples) {
  viewport.zoomToFit(idleViewTotal(requestedSamples));
}

}
