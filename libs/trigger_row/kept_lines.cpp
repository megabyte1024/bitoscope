/*
 * SPDX-License-Identifier: MIT
 */

#include "kept_lines.h"

#include <algorithm>
#include <utility>

namespace bitoscope::trigger_row {

size_t KeptLines::mostBytes(size_t lines, uint64_t samples) {
  constexpr uint64_t kPartlyDropped = 1;
  const uint64_t blocks = samples / kBlockSamples + (samples % kBlockSamples != 0 ? 1 : 0) + kPartlyDropped;
  return samples == 0 ? 0 : static_cast<size_t>(blocks) * blockBytes(lines);
}

KeptLines::KeptLines(size_t lines) : lines_(lines), front_(lines) {}

void KeptLines::add(std::span<const std::span<const uint8_t>> lines, uint64_t firstSample, uint64_t samples) {
  for (uint64_t done = 0; done < samples;) {
    const uint64_t inBlock = (dropped_ + samples_) % kBlockSamples;
    if (dropped_ + samples_ == used_.size() * kBlockSamples) {
      if (free_.empty()) {
        used_.push_back(std::make_unique_for_overwrite<uint8_t[]>(blockBytes(lines_)));
      } else {
        used_.push_back(std::move(free_.back()));
        free_.pop_back();
      }
    }
    const uint64_t now = (std::min)(samples - done, kBlockSamples - inBlock);
    for (size_t i = 0; i < lines_; ++i) {
      const auto from = lines[i].subspan(static_cast<size_t>((firstSample + done) / 8),
                                         static_cast<size_t>((now + 7) / 8));
      std::ranges::copy(from, used_.back().get() + i * kLineBytes + inBlock / 8);
    }
    done += now;
    samples_ += now;
  }
}

KeptLines::Piece KeptLines::front() {
  const uint64_t samples = (std::min)(samples_, kBlockSamples - dropped_);
  for (size_t i = 0; i < lines_; ++i) {
    front_[i] = {used_.front().get() + i * kLineBytes + dropped_ / 8, static_cast<size_t>((samples + 7) / 8)};
  }
  return {front_, samples};
}

void KeptLines::drop(uint64_t samples) {
  samples_ -= samples;
  dropped_ += samples;
  if (dropped_ != kBlockSamples) return;
  dropped_ = 0;
  free_.push_back(std::move(used_.front()));
  used_.pop_front();
}

void KeptLines::letGo() {
  used_.clear();
  free_.clear();
  dropped_ = 0;
  samples_ = 0;
}

}
