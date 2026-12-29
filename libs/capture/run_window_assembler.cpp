/*
 * SPDX-License-Identifier: MIT
 */

#include "run_window_assembler.h"

#include <cstddef>
#include <format>
#include <new>
#include <utility>


namespace bitoscope::capture {

namespace {

constexpr uint32_t kSamplesPerByte = 8;

}

RunWindowAssembler::RunWindowAssembler(uint32_t channels, uint32_t samples_per_window)
    : channels_(channels), window_bytes_(samples_per_window / kSamplesPerByte) {}

std::expected<RunWindowAssembler, std::string> RunWindowAssembler::create(uint32_t channels,
                                                                         uint32_t samples_per_window) {
  if (channels == 0) return std::unexpected(std::string("run window assembler needs at least one channel"));
  if (samples_per_window == 0 || samples_per_window % kSamplesPerByte != 0) {
    return std::unexpected(std::format("window of {} samples is not whole number of bytes", samples_per_window));
  }
  try {
    RunWindowAssembler assembler(channels, samples_per_window);
    assembler.pending_.resize(channels);
    assembler.cursor_.resize(channels);
    assembler.heads_.resize(channels);
    assembler.raw_.resize(channels);
    assembler.out_.resize(channels);
    return assembler;
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::format("no memory for run window assembler of {} channels", channels));
  }
}

std::expected<void, std::string> RunWindowAssembler::add(uint64_t first_sample, uint64_t num_samples,
                                                         std::span<const std::span<const uint8_t>> segments,
                                                         const Emit& emit) {
  if (num_samples % kSamplesPerByte != 0) {
    return std::unexpected(std::format("run chunk of {} samples is not whole number of bytes", num_samples));
  }
  if (first_sample != next_sample_) {
    return std::unexpected(
        std::format("run chunk starts at sample {}, sample {} expected", first_sample, next_sample_));
  }
  if (segments.size() != channels_) {
    return std::unexpected(std::format("run chunk has {} channels, {} expected", segments.size(), channels_));
  }
  if (cut_failed_) {
    return std::unexpected(std::format("run windows from sample {} on could not be cut", window_start_));
  }
  const uint64_t bytes = num_samples / kSamplesPerByte;
  for (uint32_t c = 0; c < channels_; ++c) {
    const auto measured = measureRunSegment(segments[c]);
    if (!measured) {
      return std::unexpected(std::format("run chunk at sample {}, channel {}: {}", first_sample, c, measured.error()));
    }
    if (*measured != bytes) {
      return std::unexpected(std::format("run chunk at sample {}, channel {} holds {} bytes, not {}", first_sample, c,
                                         *measured, bytes));
    }
  }
  cut_failed_ = true;
  try {
    for (uint32_t c = 0; c < channels_; ++c) {
      pending_[c].insert(pending_[c].end(), segments[c].begin(), segments[c].end());
    }
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::format("no memory to hold run chunk at sample {}", first_sample));
  }
  pending_bytes_ += bytes;
  next_sample_ += num_samples;
  while (pending_bytes_ >= window_bytes_) {
    if (auto emitted = emitWindow(window_bytes_, emit); !emitted) return emitted;
  }
  dropTaken();
  cut_failed_ = false;
  return {};
}

void RunWindowAssembler::dropTaken() {
  for (uint32_t c = 0; c < channels_; ++c) {
    pending_[c].erase(pending_[c].begin(), pending_[c].begin() + static_cast<std::ptrdiff_t>(cursor_[c].token));
    cursor_[c].token = 0;
  }
}

std::expected<void, std::string> RunWindowAssembler::flush(const Emit& emit) {
  if (cut_failed_ || pending_bytes_ == 0) return {};
  cut_failed_ = true;
  if (auto emitted = emitWindow(pending_bytes_, emit); !emitted) return emitted;
  dropTaken();
  cut_failed_ = false;
  return {};
}

std::expected<void, std::string> RunWindowAssembler::emitWindow(uint64_t window_bytes, const Emit& emit) {
  try {
    for (uint32_t c = 0; c < channels_; ++c) {
      heads_[c].clear();
      if (auto taken = takeRunSegmentHead(pending_[c], cursor_[c], window_bytes, heads_[c]); !taken) {
        return std::unexpected(std::format("channel {}: {}", c, taken.error()));
      }
      if (heads_[c].size() < window_bytes) {
        out_[c] = RunChannel{SegmentCodec::Runs, heads_[c]};
        continue;
      }
      raw_[c].resize(static_cast<size_t>(window_bytes));
      if (auto decoded = decodeRunSegment(heads_[c], raw_[c]); !decoded) {
        return std::unexpected(std::format("channel {}: {}", c, decoded.error()));
      }
      out_[c] = RunChannel{SegmentCodec::None, raw_[c]};
    }
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::format("no memory to cut run window at sample {}", window_start_));
  }
  const auto samples = static_cast<uint32_t>(window_bytes * kSamplesPerByte);
  const RunWindow window{window_start_, samples, samples, out_};
  if (auto taken = emit(window); !taken) return taken;
  pending_bytes_ -= window_bytes;
  window_start_ += window_bytes * kSamplesPerByte;
  return {};
}

}
