/*
 * SPDX-License-Identifier: MIT
 */

#include "open_window.h"

namespace bitoscope::capture {

OpenWindow::OpenWindow(uint64_t first_sample, uint32_t channels, uint32_t most_samples)
    : first_sample_(first_sample),
      stride_((uint64_t{most_samples} + 7) / 8),
      held_bytes_(stride_ * channels),
      bytes_(std::make_unique_for_overwrite<uint8_t[]>(static_cast<size_t>(held_bytes_))) {}

std::span<uint8_t> OpenWindow::roomAfter(uint32_t channel, uint32_t filled_samples, uint32_t samples) {
  return {bytes_.get() + channel * stride_ + filled_samples / 8, (size_t{samples} + 7) / 8};
}

std::span<const uint8_t> OpenWindow::bytes(uint32_t channel, uint32_t samples) const {
  return {bytes_.get() + channel * stride_, (size_t{samples} + 7) / 8};
}

}
