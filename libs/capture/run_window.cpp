/*
 * SPDX-License-Identifier: MIT
 */

#include "run_window.h"

#include <algorithm>
#include <format>
#include <new>

namespace bitoscope::capture {

std::expected<void, std::string> HeldRunWindow::reserve(uint32_t channels, uint32_t samples_per_window) {
  if (bytes_) return {};
  const size_t channel_bytes = static_cast<size_t>((uint64_t{samples_per_window} + 7) / 8);
  try {
    channels_.resize(channels);
    bytes_ = std::make_unique_for_overwrite<uint8_t[]>(channel_bytes * channels);
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::format("no memory to hold run windows of {} channels", channels));
  }
  channel_bytes_ = channel_bytes;
  return {};
}

std::expected<void, std::string> HeldRunWindow::hold(const RunWindow& window) {
  if (window.channels.size() != channels_.size()) {
    return std::unexpected(std::format("run window has {} channels, {} expected", window.channels.size(),
                                       channels_.size()));
  }
  for (size_t c = 0; c < channels_.size(); ++c) {
    const RunChannel& channel = window.channels[c];
    if (channel.bytes.size() > channel_bytes_) {
      return std::unexpected(std::format("channel {} of run window takes {} bytes, more than {} unpacked", c,
                                         channel.bytes.size(), channel_bytes_));
    }
    uint8_t* const room = bytes_.get() + c * channel_bytes_;
    std::copy(channel.bytes.begin(), channel.bytes.end(), room);
    channels_[c] = {channel.codec, {room, channel.bytes.size()}};
  }
  first_sample_ = window.first_sample;
  num_samples_ = window.num_samples;
  kept_samples_ = window.kept_samples;
  return {};
}

}
