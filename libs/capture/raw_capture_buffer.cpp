/*
 * SPDX-License-Identifier: MIT
 */

#include "raw_capture_buffer.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <limits>
#include <new>

#include "arena_block.h"
#include "crc32c.h"
#include "large_memory.h"
#include "lz4_block.h"
#include "run_segment.h"

namespace bitoscope::capture {

namespace {

template <typename T>
void flattenRing(std::vector<T>& ring, size_t head, size_t count) {
  const size_t size = ring.size();
  if (head + count <= size) {
    if (head != 0) std::move(ring.begin() + head, ring.begin() + head + count, ring.begin());
  } else {
    const size_t newer = head + count - size;
    const size_t from = head - newer;
    if (from != 0) std::move_backward(ring.begin(), ring.begin() + newer, ring.begin() + head);
    std::rotate(ring.begin() + from, ring.begin() + head, ring.end());
    if (from != 0) std::move(ring.begin() + from, ring.end(), ring.begin());
  }
  ring.resize(count);
}

const IndexRecord* recordAt(std::span<const IndexRecord> records, uint64_t sample) {
  const auto after = std::upper_bound(records.begin(), records.end(), sample,
                                      [](uint64_t s, const IndexRecord& r) { return s < r.first_sample_index; });
  if (after == records.begin()) return nullptr;
  const IndexRecord& at = *(after - 1);
  return sample < at.endSample() ? &at : nullptr;
}

std::expected<void, std::string> decodeBytes(SegmentCodec codec, std::span<const uint8_t> stored,
                                             std::span<uint8_t> decoded) {
  if (codec == SegmentCodec::Lz4) {
    if (auto r = bitoscope::host::lz4Decompress(stored, decoded); !r) {
      return std::unexpected(std::format("decompress: {}", r.error()));
    }
  } else if (codec == SegmentCodec::Runs) {
    if (auto r = decodeRunSegment(stored, decoded); !r) return std::unexpected(std::format("decode: {}", r.error()));
  } else if (codec == SegmentCodec::Pulses) {
    if (auto r = decodePulseSegment(stored, decoded); !r) return std::unexpected(std::format("decode: {}", r.error()));
  } else {
    std::memcpy(decoded.data(), stored.data(), stored.size());
  }
  return {};
}

PackedSegment finishedSegment(SegmentCodec codec, std::span<const uint8_t> bytes) {
  return PackedSegment{codec, bitoscope::host::crc32c(bytes), bytes};
}

}

RawCaptureBuffer::~RawCaptureBuffer() { free_worker::mayFree(memoryBytes(), "RawCaptureBuffer::~RawCaptureBuffer"); }

uint64_t RawCaptureBuffer::writtenBesideBlocks() const {
  uint64_t bytes = records_.size() * sizeof(IndexRecord) + segments_.size() * sizeof(ChannelSegment);
  if (pyramid_ && mode_ != StoreMode::Armed) {
    bytes += (std::min)(pyramidBytes(), LivePyramid::bytesFor(reservation_.plan.channels(), sampleCount()));
  }
  return bytes;
}

uint64_t RawCaptureBuffer::memoryBytes() const {
  uint64_t bytes = writtenBesideBlocks();
  for (uint64_t i = 0; i < reservation_.blockCount(); ++i) bytes += reservation_.block(i).size();
  return bytes - (std::min)(bytes, given_back_bytes_);
}

std::expected<RawCaptureBuffer, std::string> RawCaptureBuffer::create(Reservation&& reservation,
    bool pyramid) {
  if (reservation.blocks.empty() || reservation.arenaBytes() == 0) {
    return std::unexpected("capture buffer needs non-empty arena");
  }
  RawCaptureBuffer buffer;
  buffer.reservation_ = std::move(reservation);
  const CapturePlan& plan = buffer.reservation_.plan;
  auto scratch = PackScratch::create(plan.channels(), plan.samplesPerWindow(), pyramid);
  if (!scratch) return std::unexpected(scratch.error());
  buffer.scratch_ = std::move(*scratch);
  if (pyramid) {
    buffer.pyramid_capacity_ =
        pyramidCapacity(plan.channels(), plan.totalSamples(), buffer.reservation_.arenaBytes());
    auto made = LivePyramid::create(plan.channels(), buffer.pyramid_capacity_);
    if (!made) return std::unexpected(made.error());
    buffer.pyramid_ = std::move(*made);
    try {
      buffer.history_raw_.resize(static_cast<size_t>((uint64_t{plan.samplesPerWindow()} + 7) / 8));
      buffer.history_buckets_.resize(static_cast<size_t>(windowBucketBytes(plan.channels(), plan.samplesPerWindow())));
    } catch (const std::bad_alloc&) {
      return std::unexpected("out of memory for pyramid's history scratch");
    }
  }
  buffer.compress_bound_ = buffer.scratch_.region_bytes_;
  if (plan.samplesPackedTogether() != plan.samplesPerWindow()) {
    auto joining = PackScratch::create(plan.channels(), plan.samplesPackedTogether());
    if (!joining) return std::unexpected(joining.error());
    buffer.joining_scratch_ = std::move(*joining);
  }
  buffer.max_windows_ = captureIndexWindows(plan, buffer.reservation_.arenaBytes());
  try {
    buffer.records_.reserve(static_cast<size_t>(buffer.max_windows_));
    buffer.segments_.reserve(static_cast<size_t>(buffer.max_windows_) * plan.channels());
    buffer.placed_.resize(plan.channels());
    if (plan.samplesPackedTogether() != plan.samplesPerWindow()) buffer.open_ = std::make_unique<OpenWindowSlot>();
  } catch (const std::bad_alloc&) {
    return std::unexpected("out of memory reserving capture index");
  }
  buffer.live_records_ = buffer.records_.data();
  buffer.live_segments_ = buffer.segments_.data();
  return buffer;
}

std::expected<AppendOutcome,
    std::string> RawCaptureBuffer::appendWindow(bitoscope::host::WindowLease& lease) {
  if (finalized_) return std::unexpected("capture buffer is finalized");
  auto packed = packForAppend(lease);
  if (!packed) return std::unexpected(packed.error());
  return appendPacked(*packed);
}

std::expected<AppendOutcome,
    std::string> RawCaptureBuffer::appendWindow(bitoscope::host::WindowLease& lease,
    ArenaBlockSupply& supply) {
  if (finalized_) return std::unexpected("capture buffer is finalized");
  auto packed = packForAppend(lease);
  if (!packed) return std::unexpected(packed.error());
  return appendPacked(*packed, &supply);
}

std::expected<PackedWindow,
    std::string> RawCaptureBuffer::packWindow(bitoscope::host::WindowLease& lease,
    PackScratch& scratch) const {
  if (!lease.valid()) return std::unexpected("window lease is empty");

  const CapturePlan& plan = reservation_.plan;
  const bitoscope::host::WindowInfo& info = lease.info();
  if (auto checked = checkWindowInfo(info); !checked) return std::unexpected(checked.error());
  const uint64_t need = (uint64_t{info.num_samples} + 7) / 8;
  for (uint32_t c = 0; c < plan.channels(); ++c) {
    const std::span<const uint8_t> src = lease.channel(c);
    if (src.size() < need) {
      return std::unexpected(std::format(
          "window buffer holds {} bytes per channel, {} samples need {}", src.size(),
          info.num_samples, need));
    }
  }
  if (auto checked = checkScratch(scratch); !checked) return std::unexpected(checked.error());

  for (uint32_t c = 0; c < plan.channels(); ++c) {
    const std::span<uint8_t> raw = lease.channel(c).first(static_cast<size_t>(need));
    if (const uint32_t used = info.num_samples % 8; used != 0) {
      raw[raw.size() - 1] &= static_cast<uint8_t>((1u << used) - 1u);
    }

    if (open_) {
      scratch.segments_[c] = PackedSegment{SegmentCodec::None, 0, raw};
      continue;
    }
    auto segment = packSegment(raw, scratch, c);
    if (!segment) return std::unexpected(segment.error());
    scratch.segments_[c] = *segment;
  }
  WindowBuckets buckets;
  if (wantsBuckets()) {
    const uint32_t stride = maxWindowBuckets(plan.samplesPerWindow());
    for (uint32_t c = 0; c < plan.channels(); ++c) {
      buckets.count = windowBucketBits(info.first_sample_index, info.num_samples,
                                       lease.channel(c).first(static_cast<size_t>(need)),
                                       scratch.buckets().subspan(uint64_t{c} * stride, stride));
    }
    buckets.first_bucket = info.first_sample_index / Pyramid::kBaseBucketSamples;
    buckets.stride = stride;
    buckets.bits = scratch.buckets();
  }
  return PackedWindow{info, std::span<const PackedSegment>(scratch.segments_), buckets};
}

std::expected<void, std::string> RawCaptureBuffer::checkScratch(const PackScratch& scratch) const {
  const CapturePlan& plan = reservation_.plan;
  if (scratch.channels_ != plan.channels() || scratch.region_bytes_ != compress_bound_ ||
      scratch.segments_.size() != plan.channels() ||
      (pyramid_ && scratch.bucket_bytes_ < windowBucketBytes(plan.channels(), plan.samplesPerWindow()))) {
    return std::unexpected(std::format(
        "pack scratch was made for {} channels and {}-byte regions, capture has {} "
        "channels and {}-byte regions",
        scratch.channels_, scratch.region_bytes_, plan.channels(), compress_bound_));
  }
  return {};
}

std::expected<PackedWindow, std::string> RawCaptureBuffer::packRunWindow(const RunWindow& window,
    PackScratch& scratch, RunPacking packing) const {
  const CapturePlan& plan = reservation_.plan;
  bitoscope::host::WindowInfo info;
  info.first_sample_index = window.first_sample;
  info.sample_rate_milli_hz = plan.sampleRateMilliHz();
  info.num_channels = static_cast<uint32_t>(window.channels.size());
  info.num_samples = window.kept_samples;
  if (auto checked = checkWindowInfo(info); !checked) return std::unexpected(checked.error());
  if (auto checked = checkScratch(scratch); !checked) return std::unexpected(checked.error());

  const uint32_t samples = window.kept_samples;
  const size_t need = static_cast<size_t>((uint64_t{samples} + 7) / 8);
  const uint32_t stride = maxWindowBuckets(plan.samplesPerWindow());
  const bool wants_buckets = wantsBuckets();
  WindowBuckets buckets;
  for (uint32_t c = 0; c < plan.channels(); ++c) {
    RunChannel channel = window.channels[c];
    if (samples != window.num_samples) {
      const auto raw = unpackRunChannel(window, c, scratch);
      if (!raw) return std::unexpected(raw.error());
      if (const uint32_t used = samples % 8; used != 0) (*raw)[need - 1] &= static_cast<uint8_t>((1u << used) - 1u);
      channel = {SegmentCodec::None, raw->first(need)};
    }
    if (open_) {
      scratch.segments_[c] = PackedSegment{channel.codec, 0, channel.bytes};
    } else if (packing == RunPacking::AsTheyCame) {
      scratch.segments_[c] = finishedSegment(channel.codec, channel.bytes);
    } else {
      auto segment = channel.codec == SegmentCodec::Runs ? packRuns(channel.bytes, need, scratch, c)
                                                         : packSegment(channel.bytes, scratch, c);
      if (!segment) return std::unexpected(segment.error());
      scratch.segments_[c] = *segment;
    }
    if (!wants_buckets) continue;
    const std::span<uint8_t> out = scratch.buckets().subspan(uint64_t{c} * stride, stride);
    if (channel.codec == SegmentCodec::Runs && window.first_sample % Pyramid::kBaseBucketSamples == 0) {
      const auto count = runWindowBucketBits(window.first_sample, samples, channel.bytes, out);
      if (!count) return std::unexpected(count.error());
      buckets.count = *count;
      continue;
    }
    if (channel.codec == SegmentCodec::Runs) {
      const auto raw = unpackRunChannel(window, c, scratch);
      if (!raw) return std::unexpected(raw.error());
      channel.bytes = *raw;
    }
    buckets.count = windowBucketBits(window.first_sample, samples, channel.bytes, out);
  }
  if (wants_buckets) {
    buckets.first_bucket = window.first_sample / Pyramid::kBaseBucketSamples;
    buckets.stride = stride;
    buckets.bits = scratch.buckets();
  }
  return PackedWindow{info, std::span<const PackedSegment>(scratch.segments_), buckets};
}

std::expected<std::span<uint8_t>, std::string> RawCaptureBuffer::unpackRunChannel(const RunWindow& window,
    uint32_t channel, PackScratch& scratch) {
  const size_t bytes = static_cast<size_t>((uint64_t{window.num_samples} + 7) / 8);
  try {
    scratch.unpacked_runs_.resize(bytes * window.channels.size());
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::format("no memory to unpack window at sample {}", window.first_sample));
  }
  const std::span<uint8_t> raw = std::span(scratch.unpacked_runs_).subspan(channel * bytes, bytes);
  if (auto decoded = decodeBytes(window.channels[channel].codec, window.channels[channel].bytes, raw); !decoded) {
    return std::unexpected(decoded.error());
  }
  return raw;
}

std::expected<PackedSegment, std::string> RawCaptureBuffer::packRuns(std::span<const uint8_t> runs,
    size_t canonical_bytes, PackScratch& scratch, uint32_t channel) const {
  const std::span<uint8_t> room = scratch.room(channel).first((std::min)(runs.size(), scratch.room(channel).size()));
  const auto pulses = scratch.pulses_.packRunsIfFits(runs, canonical_bytes, room);
  if (!pulses) return std::unexpected(pulses.error());
  if (*pulses) return finishedSegment(SegmentCodec::Pulses, room.first(**pulses));
  return finishedSegment(SegmentCodec::Runs, runs);
}

std::expected<PackedSegment, std::string> RawCaptureBuffer::packSegment(std::span<const uint8_t> raw,
    PackScratch& scratch, uint32_t channel) const {
  const std::span<uint8_t> room = scratch.room(channel);
  static_assert(kPackAcceptPercent < 100, "stored segment never takes more arena than raw one");
  const uint64_t most = uint64_t{raw.size()} * kPackAcceptPercent / 100;

  const auto pulses = scratch.pulses_.packIfFits(raw, room.first(static_cast<size_t>(most)));
  if (!pulses) return std::unexpected(pulses.error());
  if (*pulses) return finishedSegment(SegmentCodec::Pulses, room.first(**pulses));

  const auto lz4 = bitoscope::host::lz4Compress(raw, room);
  if (!lz4) return std::unexpected(lz4.error());
  if (*lz4 <= most) return finishedSegment(SegmentCodec::Lz4, room.first(*lz4));
  return finishedSegment(SegmentCodec::None, raw);
}

std::expected<AppendOutcome,
    std::string> RawCaptureBuffer::appendPacked(const PackedWindow& packed,
    ArenaBlockSupply* supply) {
  if (finalized_) return std::unexpected("capture buffer is finalized");
  if (mode_ == StoreMode::Armed) {
    return std::unexpected(
        "capture buffer is armed: its windows go through appendArmed() until "
        "settleHistory()");
  }
  if (auto checked = checkPacked(packed, sampleCount()); !checked) {
    return std::unexpected(checked.error());
  }
  if (open_) return appendToOpenWindow(packed, supply);
  const bitoscope::host::WindowInfo& info = packed.info;

  const std::optional<Trial> trial = trialPlace(packed);
  const bool past_pyramid = pyramid_ && info.first_sample_index + info.num_samples > pyramid_capacity_;
  if (!trial || records_.size() >= max_windows_ || past_pyramid) {
    return storeNoMore(info.num_samples, AppendOutcome::Full);
  }
  const auto taken = takePlacedBlocks(info.first_sample_index, supply);
  if (!taken) return std::unexpected(taken.error());
  if (*taken != AppendOutcome::Stored) return storeNoMore(info.num_samples, *taken);

  storePlaced(packed, *trial, records_.size());
  stored_samples_ += info.num_samples;
  if (supply != nullptr) prepareNextBlock(*supply, info.first_sample_index + info.num_samples);
  return AppendOutcome::Stored;
}

std::expected<AppendOutcome, std::string> RawCaptureBuffer::appendToOpenWindow(const PackedWindow& packed,
    ArenaBlockSupply* supply) {
  const CapturePlan& plan = reservation_.plan;
  const bitoscope::host::WindowInfo& info = packed.info;
  if (filling_ && filling_->samples() + uint64_t{info.num_samples} > plan.samplesPackedTogether()) {
    if (auto done = packOpenWindow(); !done) return std::unexpected(done.error());
  }
  const uint32_t before = filling_ ? filling_->samples() : 0;
  if (before % 8 != 0) {
    return std::unexpected(std::format("window at sample {} does not start on byte boundary", info.first_sample_index));
  }
  const auto full = [&] { return storeNoMore(info.num_samples, AppendOutcome::Full); };
  const uint32_t samples = before + info.num_samples;
  const bool past_pyramid = pyramid_ && info.first_sample_index + info.num_samples > pyramid_capacity_;
  if (past_pyramid || records_.size() >= max_windows_) return full();
  const auto unpacked = [bytes = (uint64_t{samples} + 7) / 8](uint32_t) { return bytes; };
  if (!trialPlace(unpacked)) return full();
  const auto taken = takePlacedBlocks(info.first_sample_index, supply);
  if (!taken) return std::unexpected(taken.error());
  if (*taken != AppendOutcome::Stored) return storeNoMore(info.num_samples, *taken);
  if (!filling_) {
    try {
      filling_ = std::make_shared<OpenWindow>(info.first_sample_index, plan.channels(), plan.samplesPackedTogether());
    } catch (const std::bad_alloc&) {
      return full();
    }
    open_->set(filling_);
  }
  for (uint32_t c = 0; c < plan.channels(); ++c) {
    const PackedSegment& segment = packed.segments[c];
    if (auto decoded = decodeBytes(segment.codec, segment.bytes, filling_->roomAfter(c, before, info.num_samples));
        !decoded) {
      return std::unexpected(std::format("channel {} at sample {}: {}", c, info.first_sample_index, decoded.error()));
    }
  }
  if (pyramid_) pyramid_->fold(packed.buckets);
  filling_->filled(samples);
  readable_end_.value.store(info.first_sample_index + info.num_samples, std::memory_order_release);
  stored_samples_ += info.num_samples;
  if (samples == plan.samplesPackedTogether()) {
    if (auto done = packOpenWindow(); !done) return std::unexpected(done.error());
  }
  if (supply != nullptr) prepareNextBlock(*supply, info.first_sample_index + info.num_samples);
  return AppendOutcome::Stored;
}

std::expected<void, std::string> RawCaptureBuffer::packOpenWindow() {
  if (!filling_) return {};
  const uint32_t samples = filling_->samples();
  if (samples != 0) {
    const CapturePlan& plan = reservation_.plan;
    for (uint32_t c = 0; c < plan.channels(); ++c) {
      auto segment = packSegment(filling_->bytes(c, samples), joining_scratch_, c);
      if (!segment) return std::unexpected(segment.error());
      joining_scratch_.segments_[c] = *segment;
    }
    PackedWindow packed{{}, joining_scratch_.segments_, {}};
    packed.info.first_sample_index = filling_->firstSample();
    packed.info.sample_rate_milli_hz = plan.sampleRateMilliHz();
    packed.info.num_channels = plan.channels();
    packed.info.num_samples = samples;
    const std::optional<Trial> trial = trialPlace(packed);
    if (!trial) return std::unexpected("packed window takes more room than its samples unpacked");
    if (auto taken = takePlacedBlocks(packed.info.first_sample_index, nullptr); !taken) {
      return std::unexpected(taken.error());
    }
    storePlaced(packed, *trial, records_.size());
  }
  open_->set(nullptr);
  filling_.reset();
  return {};
}

std::expected<void, std::string> RawCaptureBuffer::finalize() {
  if (auto packed = packOpenWindow(); !packed) return packed;
  finalized_ = true;
  scratch_ = PackScratch();
  joining_scratch_ = PackScratch();
  if (pyramidHistory() != PyramidHistory::Pending) {
    history_raw_ = {};
    history_buckets_ = {};
  }
  return {};
}

void RawCaptureBuffer::prepareNextBlock(ArenaBlockSupply& supply, uint64_t stored_end) const {
  const uint64_t block_bytes = reservation_.block_bytes;
  const uint64_t next = (cursor_ + block_bytes / 2) / block_bytes;
  if (next >= reservation_.blockCount() || reservation_.blocks[static_cast<size_t>(next)]) return;
  const CapturePlan& plan = reservation_.plan;
  const uint64_t next_slot = (stored_end + plan.samplesPerWindow() - 1) / plan.samplesPerWindow();
  const uint64_t raw_left = next_slot >= plan.slots()
                                ? 0
                                : (plan.slots() - next_slot - 1) * plan.slotBytes(0) + plan.slotBytes(plan.slots() - 1);
  if (raw_left <= next * block_bytes - cursor_) return;
  supply.prepare(next, reservation_.blockSize(next));
}

std::expected<void, std::string> RawCaptureBuffer::armHistory(uint64_t retain_samples) {
  if (finalized_) return std::unexpected("capture buffer is finalized");
  if (mode_ != StoreMode::Linear) {
    return std::unexpected(mode_ == StoreMode::Armed
                               ? "capture buffer is already armed"
                               : "capture buffer has settled its history; it arms once");
  }
  if (!records_.empty() || overflowSamples() != 0) {
    return std::unexpected(
        "capture buffer already holds windows; only empty buffer can be armed");
  }
  if (retain_samples == 0) {
    return std::unexpected("armed history must retain at least one sample");
  }
  if (max_windows_ == 0) {
    return std::unexpected("capture buffer has no index to arm");
  }
  if (open_) return std::unexpected("capture buffer that packs several windows together cannot be armed");
  mode_ = StoreMode::Armed;
  buckets_live_.value.store(false, std::memory_order_release);
  published_.store(kNotReadable);
  retain_samples_ = retain_samples;
  rec_head_ = 0;
  rec_count_ = 0;
  armed_end_ = 0;
  head_ = cursor_;
  wrapped_ = false;
  return {};
}

std::expected<AppendOutcome,
    std::string> RawCaptureBuffer::appendArmed(const PackedWindow& packed) {
  if (finalized_) return std::unexpected("capture buffer is finalized");
  if (mode_ != StoreMode::Armed) {
    return std::unexpected(mode_ == StoreMode::Linear
                               ? "capture buffer is not armed: armHistory() first"
                               : "capture buffer has settled its history: later windows go "
                                 "through appendPacked()");
  }
  if (auto checked = checkPacked(packed, armed_end_); !checked) {
    return std::unexpected(checked.error());
  }
  const bitoscope::host::WindowInfo& info = packed.info;
  const uint64_t end = info.first_sample_index + info.num_samples;
  retireHistory(info.first_sample_index, end);
  const std::optional<Trial> trial = trialPlace(packed);
  if (!trial || rec_count_ >= max_windows_) return AppendOutcome::NoRoomWhileArmed;
  if (auto taken = takePlacedBlocks(info.first_sample_index, nullptr); !taken) return std::unexpected(taken.error());
  storePlaced(packed, *trial, (rec_head_ + rec_count_) % max_windows_);
  ++rec_count_;
  stored_samples_ += info.num_samples;
  armed_end_ = end;
  return AppendOutcome::Stored;
}

std::expected<AppendOutcome,
    std::string> RawCaptureBuffer::appendWindowArmed(bitoscope::host::WindowLease& lease) {
  auto packed = packForAppend(lease);
  if (!packed) return std::unexpected(packed.error());
  return appendArmed(*packed);
}

std::expected<uint64_t, std::string> RawCaptureBuffer::settleHistory(uint64_t requested_begin,
    uint64_t requested_end) {
  if (finalized_) return std::unexpected("capture buffer is finalized");
  if (mode_ != StoreMode::Armed) {
    return std::unexpected(mode_ == StoreMode::Linear
                               ? "capture buffer is not armed: it has no history to settle"
                               : "capture buffer has already settled its history");
  }
  if (rec_count_ == 0) return std::unexpected("armed capture buffer holds no history");
  while (rec_count_ > 1 && record(0).endSample() <= requested_begin) evictOldest();
  while (rec_count_ > 1 && record(rec_count_ - 1).first_sample_index >= requested_end) dropNewest();
  const uint64_t origin = record(0).first_sample_index;
  origin_ = origin;
  flattenIndex();
  stored_samples_ = 0;
  for (IndexRecord& r : records_) {
    r.first_sample_index -= origin;
    stored_samples_ += r.num_samples;
  }
  head_ = segments_.front().storage_offset;
  wrapped_ = head_ >= cursor_;
  rec_head_ = 0;
  rec_count_ = 0;
  mode_ = StoreMode::Settled;
  history_windows_ = records_.size();
  history_end_.value.store(records_.back().endSample(), std::memory_order_relaxed);
  if (pyramid_) {
    history_.value.store(PyramidHistory::Pending, std::memory_order_release);
    buckets_live_.value.store(true, std::memory_order_release);
  }
  published_.store(records_.size());
  return origin;
}

std::string RawCaptureBuffer::describeSample(uint64_t store_sample) const {
  if (origin_ == 0) return std::to_string(store_sample);
  return std::format("{} (sample {} of capture)", store_sample + origin_, store_sample);
}

std::expected<void, std::string> RawCaptureBuffer::read(uint32_t channel, uint64_t first_byte,
    std::span<uint8_t> out) const {
  std::span<const IndexRecord> records = publishedRecords();
  if (published_.load(std::memory_order_relaxed) == kNotReadable) {
    return std::unexpected(
        "capture buffer is armed: its history is read once settleHistory() has made it "
        "capture");
  }
  const CapturePlan& plan = reservation_.plan;
  if (channel >= plan.channels()) {
    return std::unexpected(std::format("channel {} does not exist, capture has {}", channel,
                                       plan.channels()));
  }
  if (out.empty()) return {};
  if (first_byte > (std::numeric_limits<uint64_t>::max)() / 8) {
    return std::unexpected(std::format("byte {} is beyond any sample index", first_byte));
  }

  uint64_t byte = first_byte;
  const IndexRecord* rec = recordAt(records, byte * 8);
  size_t done = 0;
  while (done < out.size()) {
    const uint64_t sample = byte * 8;
    if (rec == nullptr) {
      if (const size_t n = readOpenWindow(channel, byte, out.subspan(done)); n != 0) {
        done += n;
        byte += n;
        continue;
      }
      records = publishedRecords();
      rec = recordAt(records, sample);
      if (rec == nullptr) return std::unexpected(std::format("sample {} is not stored", describeSample(sample)));
    }
    if (rec->first_sample_index % 8 != 0) {
      return std::unexpected(std::format(
          "window at sample {} does not start on byte boundary", rec->first_sample_index));
    }
    const size_t window = static_cast<size_t>(rec - records.data());
    const uint64_t in_window = byte - rec->first_sample_index / 8;
    const uint64_t window_bytes = (uint64_t{rec->num_samples} + 7) / 8;
    const uint64_t n = (std::min)(window_bytes - in_window, uint64_t{out.size() - done});
    const bool partial_last = rec->num_samples % 8 != 0;
    if (partial_last && window + 1 < records.size() && in_window + n == window_bytes) {
      return std::unexpected(std::format(
          "byte {} straddles end of window at sample {} and window after it",
          byte + n - 1, rec->first_sample_index));
    }

    auto decoded = decodeSegment(window, channel, window_bytes);
    if (!decoded) return std::unexpected(decoded.error());
    std::memcpy(out.data() + done, decoded->data() + in_window, static_cast<size_t>(n));
    done += static_cast<size_t>(n);
    byte += n;
    rec = window + 1 < records.size() && records[window + 1].first_sample_index == byte * 8 ? &records[window + 1]
                                                                                             : nullptr;
  }
  return {};
}

size_t RawCaptureBuffer::readOpenWindow(uint32_t channel, uint64_t first_byte, std::span<uint8_t> out) const {
  const std::shared_ptr<const OpenWindow> window = open_ ? open_->now() : nullptr;
  if (!window || first_byte < window->firstSample() / 8) return 0;
  const std::span<const uint8_t> bytes = window->bytes(channel, window->samples());
  const uint64_t from = first_byte - window->firstSample() / 8;
  if (from >= bytes.size()) return 0;
  const size_t n = (std::min)(out.size(), bytes.size() - static_cast<size_t>(from));
  std::memcpy(out.data(), bytes.data() + from, n);
  return n;
}

std::optional<IndexRecord> RawCaptureBuffer::windowAt(uint64_t sample) const {
  while (sample < readableSampleCount()) {
    if (const IndexRecord* rec = recordAt(publishedRecords(), sample)) return *rec;
    const std::shared_ptr<const OpenWindow> window = open_ ? open_->now() : nullptr;
    if (window && sample >= window->firstSample()) return IndexRecord{window->firstSample(), window->samples()};
    if (!open_) break;
  }
  return std::nullopt;
}

std::expected<bool, std::string> RawCaptureBuffer::readWholeWindow(uint32_t channel,
    uint64_t first_sample, std::span<uint8_t> out) const {
  const std::span<const IndexRecord> records = publishedRecords();
  if (channel >= reservation_.plan.channels()) {
    return std::unexpected(std::format("channel {} does not exist, capture has {}", channel,
                                       reservation_.plan.channels()));
  }
  const auto at = std::partition_point(records.begin(), records.end(), [&](const IndexRecord& r) {
    return r.first_sample_index < first_sample;
  });
  if (at == records.end() || at->first_sample_index != first_sample) return false;
  if (out.size() != (uint64_t{at->num_samples} + 7) / 8) return false;
  if (auto decoded = decodeSegmentInto(static_cast<size_t>(at - records.begin()), channel, out); !decoded) {
    return std::unexpected(decoded.error());
  }
  return true;
}

std::expected<Reservation, std::string> RawCaptureBuffer::releaseReservation() {
  if (!finalized_) return std::unexpected("capture buffer is not finalized");
  if (released_) return std::unexpected("capture buffer's memory was already released");
  if (blocks_released_) {
    return std::unexpected("capture buffer's unused memory was given back; new capture needs new reservation");
  }
  released_ = true;
  published_.store(0);
  readable_end_.value.store(0, std::memory_order_release);
  records_.clear();
  segments_.clear();
  return std::move(reservation_);
}

std::span<const IndexRecord> RawCaptureBuffer::indexRange(uint64_t first, uint64_t end) const {
  const std::span<const IndexRecord> records = publishedRecords();
  if (first >= end) return {};
  const auto lo = std::partition_point(records.begin(), records.end(),
                                       [&](const IndexRecord& r) { return r.endSample() <= first; });
  const auto hi = std::partition_point(lo, records.end(), [&](const IndexRecord& r) {
    return r.first_sample_index < end;
  });
  return records.subspan(static_cast<size_t>(lo - records.begin()), static_cast<size_t>(hi - lo));
}

std::expected<void,
    std::string> RawCaptureBuffer::summarizeHistory(const std::atomic<bool>& stop) {
  if (!pyramid_ || history_.value.load(std::memory_order_acquire) != PyramidHistory::Pending) {
    return std::unexpected("this capture has no settled history waiting to be summarized");
  }
  const CapturePlan& plan = reservation_.plan;
  const uint32_t stride = maxWindowBuckets(plan.samplesPerWindow());
  for (uint64_t w = 0; w < history_windows_; ++w) {
    if (stop.load(std::memory_order_relaxed)) return failHistorySummary("capture ended before it was done");
    const IndexRecord& rec = live_records_[w];
    const uint64_t bytes = (uint64_t{rec.num_samples} + 7) / 8;
    const std::span<uint8_t> raw = std::span<uint8_t>(history_raw_).first(static_cast<size_t>(bytes));
    WindowBuckets buckets;
    for (uint32_t c = 0; c < plan.channels(); ++c) {
      if (auto decoded = decodeSegmentInto(static_cast<size_t>(w), c, raw); !decoded) {
        return failHistorySummary(decoded.error());
      }
      buckets.count = windowBucketBits(rec.first_sample_index, rec.num_samples, raw,
                                       std::span<uint8_t>(history_buckets_).subspan(uint64_t{c} * stride, stride));
    }
    buckets.first_bucket = rec.first_sample_index / Pyramid::kBaseBucketSamples;
    buckets.stride = stride;
    buckets.bits = history_buckets_;
    constexpr bool concurrentWriters = true;
    pyramid_->fold(buckets, concurrentWriters);
  }
  history_.value.store(PyramidHistory::Ready, std::memory_order_release);
  return {};
}

std::unexpected<std::string> RawCaptureBuffer::failHistorySummary(std::string why) {
  history_error_ = why;
  history_.value.store(PyramidHistory::Failed, std::memory_order_release);
  return std::unexpected(std::move(why));
}

std::expected<uint64_t, std::string> RawCaptureBuffer::releaseUnusedBlocks() {
  if (!finalized_) return std::unexpected("capture buffer is not finalized");
  if (released_) return std::unexpected("capture buffer's memory was already released");
  if (mode_ == StoreMode::Armed) return std::unexpected("armed history's memory is not given back");
  const uint64_t block = reservation_.block_bytes;
  std::vector<bool> holds_segment(reservation_.blocks.size(), false);
  for (const ChannelSegment& seg : segments_) holds_segment[static_cast<size_t>(seg.storage_offset / block)] = true;
  uint64_t freed = 0;
  for (uint64_t i = 0; i < reservation_.blocks.size(); ++i) {
    if (holds_segment[static_cast<size_t>(i)] || !reservation_.blocks[static_cast<size_t>(i)]) continue;
    freed += reservation_.blockSize(i);
    reservation_.blocks[static_cast<size_t>(i)].reset();
  }
  if (!blocks_released_) given_back_bytes_ = givePagesBackOutsideOfSamples();
  blocks_released_ = true;
  return freed;
}

uint64_t RawCaptureBuffer::givePagesBackOutsideOfSamples() {
  using Range = std::pair<uint64_t, uint64_t>;
  const std::array<Range, 2> unused = wrapped_ ? std::array<Range, 2>{Range{cursor_, head_}, Range{0, 0}}
                                               : std::array<Range, 2>{Range{0, head_}, Range{cursor_, arenaBytes()}};
  uint64_t given = 0;
  for (uint64_t i = 0; i < reservation_.blockCount(); ++i) {
    const std::shared_ptr<uint8_t[]>& block = reservation_.blocks[static_cast<size_t>(i)];
    if (!block) continue;
    const uint64_t start = i * reservation_.block_bytes;
    const uint64_t end = start + reservation_.blockSize(i);
    for (const auto& [from, to] : unused) {
      const uint64_t first = (std::max)(from, start);
      const uint64_t last = (std::min)(to, end);
      if (first >= last) continue;
      given += givePagesOfBlockBack(block, static_cast<size_t>(first - start), static_cast<size_t>(last - start));
    }
  }
  return given;
}

std::expected<void, std::string> RawCaptureBuffer::pyramidSummary(uint32_t channel, uint64_t begin,
    uint64_t end, std::span<Bucket> out) const {
  if (!pyramid_) return std::unexpected("this capture builds no pyramid");
  const uint64_t available = readableSampleCount();
  if (begin < history_end_.value.load(std::memory_order_relaxed)) {
    switch (history_.value.load(std::memory_order_acquire)) {
      case PyramidHistory::Pending:
        return std::unexpected("history before trigger is still being summarized");
      case PyramidHistory::Failed:
        return std::unexpected(std::format("history before trigger could not be summarized: {}", history_error_));
      case PyramidHistory::None:
      case PyramidHistory::Ready:
        break;
    }
  }
  return pyramid_->summary(channel, begin, end, available, out);
}

uint8_t RawCaptureBuffer::pyramidRangeExact(uint32_t channel, uint64_t begin, uint64_t end) const {
  if (!pyramid_) return 0;
  if (begin < history_end_.value.load(std::memory_order_relaxed) &&
      history_.value.load(std::memory_order_acquire) != PyramidHistory::Ready &&
      history_.value.load(std::memory_order_acquire) != PyramidHistory::None) {
    return 0;
  }
  return pyramid_->exactRange(channel, begin, end, readableSampleCount());
}

std::expected<std::vector<uint8_t>,
    std::string> RawCaptureBuffer::decodeSegment(size_t window_index, uint32_t channel,
    uint64_t window_bytes) const {
  std::vector<uint8_t> decoded(static_cast<size_t>(window_bytes));
  if (auto r = decodeSegmentInto(window_index, channel, decoded); !r) return std::unexpected(r.error());
  return decoded;
}

std::expected<void, std::string> RawCaptureBuffer::decodeSegmentInto(size_t window_index,
    uint32_t channel, std::span<uint8_t> decoded) const {
  segment_decode_calls_.value.fetch_add(1, std::memory_order_relaxed);
  const CapturePlan& plan = reservation_.plan;
  const ChannelSegment& seg = live_segments_[window_index * plan.channels() + channel];
  const std::span<const uint8_t> stored = reservation_.at(seg.storage_offset, seg.storedBytes());
  if (stored.size() != seg.storedBytes()) {
    return std::unexpected(std::format(
        "segment for channel {} at sample {} is recorded at arena offset {}, which is not "
        "in arena", channel, describeSample(live_records_[window_index].first_sample_index),
        seg.storage_offset));
  }
  if (bitoscope::host::crc32c(stored) != seg.payload_crc32c) {
    return std::unexpected(std::format(
        "segment for channel {} at sample {} failed its checksum", channel,
        describeSample(live_records_[window_index].first_sample_index)));
  }
  if (auto r = decodeBytes(seg.codec(), stored, decoded); !r) {
    return std::unexpected(std::format("segment for channel {} at sample {} failed to {}", channel,
                                       describeSample(live_records_[window_index].first_sample_index), r.error()));
  }
  return {};
}

std::optional<uint64_t> RawCaptureBuffer::ringPlace(uint64_t at, uint64_t bytes,
    bool& wrapped) const {
  if (!wrapped) {
    if (const auto here = reservation_.place(at, bytes)) return here;
    const auto front = reservation_.place(0, bytes);
    if (!front || *front + bytes > head_) return std::nullopt;
    wrapped = true;
    return front;
  }
  const auto here = reservation_.place(at, bytes);
  if (!here || *here + bytes > head_) return std::nullopt;
  return here;
}

std::optional<RawCaptureBuffer::Trial> RawCaptureBuffer::trialPlace(const PackedWindow& packed) {
  return trialPlace([&packed](uint32_t channel) { return uint64_t{packed.segments[channel].bytes.size()}; });
}

template <typename BytesOfChannel>
std::optional<RawCaptureBuffer::Trial> RawCaptureBuffer::trialPlace(const BytesOfChannel& bytes_of) {
  Trial trial{cursor_, wrapped_};
  for (uint32_t c = 0; c < reservation_.plan.channels(); ++c) {
    const uint64_t bytes = bytes_of(c);
    const auto at = ringPlace(trial.cursor, bytes, trial.wrapped);
    if (!at) return std::nullopt;
    placed_[c] = *at;
    trial.cursor = *at + bytes;
  }
  return trial;
}

std::expected<AppendOutcome, std::string> RawCaptureBuffer::takePlacedBlocks(uint64_t first_sample,
    ArenaBlockSupply* supply) {
  for (uint32_t c = 0; c < reservation_.plan.channels(); ++c) {
    const uint64_t index = placed_[c] / reservation_.block_bytes;
    std::shared_ptr<uint8_t[]>& block = reservation_.blocks[static_cast<size_t>(index)];
    if (block) continue;
    if (supply == nullptr) {
      return std::unexpected(std::format("window at sample {} is placed in arena block {}, which holds no memory",
                                         describeSample(first_sample), index));
    }
    auto supplied = supply->supply(index, reservation_.blockSize(index));
    if (!supplied && supplied.error().kind == BlockRefusal::Kind::Late) return std::unexpected(supplied.error().why);
    if (!supplied && supplied.error().kind == BlockRefusal::Kind::Stopped) return AppendOutcome::Stopped;
    if (!supplied || *supplied == nullptr) return AppendOutcome::Full;
    block = std::move(*supplied);
  }
  return AppendOutcome::Stored;
}

void RawCaptureBuffer::storePlaced(const PackedWindow& packed, const Trial& trial, uint64_t slot) {
  const uint32_t channels = reservation_.plan.channels();
  const bool append = slot == records_.size();
  const size_t base = static_cast<size_t>(slot) * channels;
  for (uint32_t c = 0; c < channels; ++c) {
    const PackedSegment& segment = packed.segments[c];
    const std::span<uint8_t> dst = reservation_.at(placed_[c], segment.bytes.size());
    std::memcpy(dst.data(), segment.bytes.data(), dst.size());
    const ChannelSegment stored{segment.codec, placed_[c],
                                static_cast<uint32_t>(segment.bytes.size()),
                                segment.payload_crc32c};
    if (append) {
      segments_.push_back(stored);
    } else {
      segments_[base + c] = stored;
    }
  }
  cursor_ = trial.cursor;
  wrapped_ = trial.wrapped;
  const bitoscope::host::WindowInfo& info = packed.info;
  const IndexRecord record{info.first_sample_index, info.num_samples};
  if (append) {
    records_.push_back(record);
  } else {
    records_[static_cast<size_t>(slot)] = record;
  }
  if (pyramid_ && mode_ != StoreMode::Armed && packed.buckets.count != 0) {
    pyramid_->fold(packed.buckets, history_.value.load(std::memory_order_acquire) == PyramidHistory::Pending);
  }
  if (mode_ != StoreMode::Armed) published_.store(records_.size());
}

AppendOutcome RawCaptureBuffer::storeNoMore(uint64_t samples, AppendOutcome why) {
  overflow_samples_.store(overflowSamples() + samples);
  return why;
}

void RawCaptureBuffer::retireHistory(uint64_t first, uint64_t end) {
  while (rec_count_ != 0) {
    const uint64_t second = rec_count_ >= 2 ? record(1).first_sample_index : first;
    if (end < retain_samples_ || second > end - retain_samples_) return;
    evictOldest();
  }
}

void RawCaptureBuffer::evictOldest() {
  stored_samples_ -= records_[static_cast<size_t>(rec_head_)].num_samples;
  rec_head_ = (rec_head_ + 1) % max_windows_;
  --rec_count_;
  head_ = rec_count_ == 0 ? cursor_ : segment(0, 0).storage_offset;
  wrapped_ = rec_count_ != 0 && head_ >= cursor_;
}

void RawCaptureBuffer::dropNewest() {
  --rec_count_;
  const ChannelSegment& last = segment(rec_count_ - 1, reservation_.plan.channels() - 1);
  cursor_ = last.storage_offset + last.storedBytes();
}

void RawCaptureBuffer::flattenIndex() {
  const uint32_t channels = reservation_.plan.channels();
  flattenRing(records_, static_cast<size_t>(rec_head_), static_cast<size_t>(rec_count_));
  flattenRing(segments_, static_cast<size_t>(rec_head_) * channels,
              static_cast<size_t>(rec_count_) * channels);
}

std::expected<void, std::string> RawCaptureBuffer::checkPacked(const PackedWindow& packed,
    uint64_t stored_end) const {
  const CapturePlan& plan = reservation_.plan;
  if (pyramid_ && mode_ != StoreMode::Armed && packed.buckets.count == 0) {
    return std::unexpected("capture builds pyramid and packed window carries no buckets");
  }
  const bitoscope::host::WindowInfo& info = packed.info;
  if (packed.segments.size() != plan.channels()) {
    return std::unexpected(std::format("packed window has {} segments, capture has {} "
                                       "channels",
                                       packed.segments.size(), plan.channels()));
  }
  if (auto checked = checkWindowInfo(info); !checked) return std::unexpected(checked.error());
  if (info.first_sample_index < stored_end) {
    return std::unexpected(std::format(
        "window at sample {} would overlap stored samples, which end at sample {}",
        describeSample(info.first_sample_index), describeSample(stored_end)));
  }
  if (info.first_sample_index > stored_end) {
    return std::unexpected(std::format(
        "hole: window at sample {} begins after stored samples end, so samples {} to {} ({} samples) would "
        "be missing",
        describeSample(info.first_sample_index), describeSample(stored_end),
        describeSample(info.first_sample_index - 1), info.first_sample_index - stored_end));
  }
  const uint64_t need = (uint64_t{info.num_samples} + 7) / 8;
  for (uint32_t c = 0; c < plan.channels(); ++c) {
    const PackedSegment& segment = packed.segments[c];
    const bool size_ok = segment.codec != SegmentCodec::None ? segment.bytes.size() < need
                                                             : segment.bytes.size() == need;
    if (!size_ok) {
      return std::unexpected(std::format(
          "packed segment for channel {} holds {} bytes, which window of {} samples cannot "
          "have stored",
          c, segment.bytes.size(), info.num_samples));
    }
  }
  return {};
}

std::expected<void,
    std::string> RawCaptureBuffer::checkWindowInfo(const bitoscope::host::WindowInfo& info) const {
  const CapturePlan& plan = reservation_.plan;
  if (info.num_channels != plan.channels()) {
    return std::unexpected(std::format("window has {} channels, capture has {}",
                                       info.num_channels, plan.channels()));
  }
  if (info.sample_rate_milli_hz != plan.sampleRateMilliHz()) {
    return std::unexpected(std::format("window sample rate {} mHz differs from capture's {}",
                                       info.sample_rate_milli_hz, plan.sampleRateMilliHz()));
  }
  if (info.num_samples == 0 || info.num_samples > plan.samplesPerWindow()) {
    return std::unexpected(std::format("window has {} samples, expected 1 to {}",
                                       info.num_samples, plan.samplesPerWindow()));
  }
  return {};
}

}
