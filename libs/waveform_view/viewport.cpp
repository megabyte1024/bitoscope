/*
 * SPDX-License-Identifier: MIT
 */

#include "viewport.h"

#include <algorithm>
#include <cmath>

#include "fixed_time.h"

namespace bitoscope::waveform_view {

Viewport::Viewport(uint64_t sampleRateMilliHz, uint32_t widthPixels)
    : sampleRateMilliHz_(sampleRateMilliHz), widthPixels_(widthPixels) {}

double Viewport::marginSamples(uint64_t totalSamples) {
  return (std::max)(16.0, static_cast<double>(totalSamples) * Viewport::kZoomOutMarginFraction);
}

double Viewport::maxSamplesPerPixelFor(uint64_t totalSamples) const {
  if (widthPixels_ == 0) return kMinSamplesPerPixel;
  const double margin = marginSamples(totalSamples);
  const double widest = static_cast<double>(totalSamples) + 2.0 * margin;
  return (std::max)(kMinSamplesPerPixel, widest / static_cast<double>(widthPixels_));
}

void Viewport::setWidthPixels(uint32_t widthPixels) {
  if (showsWhole_) {
    *this = resampled(widthPixels);
  } else {
    widthPixels_ = widthPixels;
  }
}

Viewport Viewport::resampled(uint32_t widthPixels) const {
  Viewport out = *this;
  out.widthPixels_ = widthPixels;
  if (widthPixels != 0 && widthPixels_ != 0) {
    out.samplesPerPixel_ =
      samplesPerPixel_ * (static_cast<double>(widthPixels_) / static_cast<double>(widthPixels));
  }
  return out;
}

double Viewport::minFirstVisibleSample() const {
  return -(1.0 - kPanKeepFraction) * samplesPerPixel_ * static_cast<double>(widthPixels_);
}

double Viewport::maxFirstVisibleSample(uint64_t totalSamples) const {
  const double visibleSamples = samplesPerPixel_ * static_cast<double>(widthPixels_);
  return (std::max)(minFirstVisibleSample(), static_cast<double>(totalSamples) - kPanKeepFraction * visibleSamples);
}

void Viewport::clampToLimits(uint64_t totalSamples) {
  samplesPerPixel_ = (std::clamp)(samplesPerPixel_, kMinSamplesPerPixel, maxSamplesPerPixelFor(totalSamples));
  firstVisibleSample_ = (std::clamp)(firstVisibleSample_, minFirstVisibleSample(), maxFirstVisibleSample(totalSamples));
}

void Viewport::place(double samplesPerPixel, double firstVisibleSample, uint64_t totalSamples) {
  samplesPerPixel_ = samplesPerPixel;
  firstVisibleSample_ = firstVisibleSample;
  clampToLimits(totalSamples);
  constexpr double kUnseenPixels = 0.5;
  showsWhole_ = sampleToPixel(0.0) >= -kUnseenPixels &&
                sampleToPixel(static_cast<double>(totalSamples)) <= static_cast<double>(widthPixels_) + kUnseenPixels;
}

void Viewport::zoomAroundPixel(double factor, double pixelX, uint64_t totalSamples) {
  if (factor <= 0.0) return;
  const double anchorSample = pixelToSample(pixelX);
  const double scale =
    (std::clamp)(samplesPerPixel_ * factor, kMinSamplesPerPixel, maxSamplesPerPixelFor(totalSamples));
  place(scale, anchorSample - pixelX * scale, totalSamples);
}

void Viewport::panPixels(double deltaPixels, uint64_t totalSamples) {
  place(samplesPerPixel_, firstVisibleSample_ + deltaPixels * samplesPerPixel_, totalSamples);
}

void Viewport::zoomToFit(uint64_t totalSamples) {
  if (widthPixels_ == 0) return;
  const double exact = static_cast<double>(totalSamples) / static_cast<double>(widthPixels_);
  place(exact, 0.0, totalSamples);
}

void Viewport::zoomTo(double samplesPerPixel, double sampleZeroPixel, uint64_t totalSamples) {
  const double scale = (std::clamp)(samplesPerPixel, kMinSamplesPerPixel, maxSamplesPerPixelFor(totalSamples));
  place(scale, -sampleZeroPixel * scale, totalSamples);
}

void Viewport::keepAfterTrim(uint64_t firstKept, uint64_t keptSamples) {
  if (samplesPerPixel_ > maxSamplesPerPixelFor(keptSamples)) {
    zoomToFit(keptSamples);
    return;
  }
  zoomTo(samplesPerPixel_, sampleToPixel(static_cast<double>(firstKept)), keptSamples);
}

void Viewport::zoom1to1(double pixelX, uint64_t totalSamples) {
  const double anchorSample = pixelToSample(pixelX);
  place(1.0, anchorSample - pixelX, totalSamples);
}

double Viewport::samplePixelX(int64_t sample) const {
  constexpr int kMostColumnsOfSample = static_cast<int>(1.0 / kMinSamplesPerPixel);
  const double wanted = static_cast<double>(sample);
  const auto columnBegin = [this](double column) { return std::floor(pixelToSample(column)); };
  double column = std::floor(sampleToPixel(wanted));
  for (int i = 0; i < kMostColumnsOfSample && columnBegin(column) < wanted; ++i) ++column;
  for (int i = 0; i < kMostColumnsOfSample && columnBegin(column - 1.0) >= wanted; ++i) --column;
  if (columnBegin(column) > wanted) --column;
  return column + 0.5;
}

double overlayColumnX(double traceLeft, double framebufferScale, double columnX) {
  return (std::round(traceLeft * framebufferScale) + columnX) / framebufferScale;
}

double filledEdge(double edge, double framebufferScale) {
  return std::ceil(edge * framebufferScale - 0.5) / framebufferScale;
}

int64_t Viewport::timePicosecondsToSample(int64_t picoseconds) const {
  return samplesFromPicoseconds(picoseconds, sampleRateMilliHz_) + timeOriginSample_;
}

}
