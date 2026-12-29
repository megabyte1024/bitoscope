/*
 * SPDX-License-Identifier: MIT
 */

#include "decode_ring_reader.h"

#include <format>
#include <utility>

#include "numbers_as_text.h"
#include "ring_encoding.h"

namespace bitoscope::plugin_ring {

using display_text::withThousands;

namespace br = bitoscope::bulk_ring;

namespace {

std::string hexId(uint64_t v) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string out = "0x";
  for (int shift = 60; shift >= 0; shift -= 4) {
    out += kDigits[(v >> shift) & 0xFu];
  }
  return out;
}

std::string inQuotes(std::string_view name) { return std::format("\"{}\"", name); }

}

std::span<const uint8_t> DecodeRecord::plane(uint32_t channel) const {
  if (kind != DecodeRecordKind::Planes || channel >= num_channels) {
    return {};
  }
  return payload.subspan(static_cast<size_t>(channel * plane_stride), static_cast<size_t>(plane_stride));
}

bool DecodeRecord::level(uint32_t channel) const {
  if (kind != DecodeRecordKind::Skip || channel >= num_channels) {
    return false;
  }
  return ((payload[channel / 8] >> (channel % 8)) & 1u) != 0;
}

std::expected<DecodeRingReader, std::string> DecodeRingReader::open(std::string_view name, uint64_t job_id,
                                                                    uint32_t num_channels, br::Timing timing) {
  if (num_channels == 0) {
    return std::unexpected(std::format("cannot read decode ring {} for no channels", inQuotes(name)));
  }
  auto ring = br::BulkRing::open(name, std::move(timing));
  if (!ring) {
    return std::unexpected(std::format("cannot read decode ring {}: {}", inQuotes(name), ring.error()));
  }
  if (ring->captureId() != job_id) {
    return std::unexpected(std::format("decode ring {} was created for job {}, but this is job {}", inQuotes(name),
                                       hexId(ring->captureId()), hexId(job_id)));
  }
  ring->removeNames();
  return DecodeRingReader(std::move(*ring), num_channels);
}

DecodeRingReader::DecodeRingReader(br::BulkRing ring, uint32_t num_channels)
    : ring_(std::move(ring)), num_channels_(num_channels) {}

DecodeRingReader::DecodeRingReader(DecodeRingReader&& other) noexcept
    : ring_(std::move(other.ring_)),
      live_(std::exchange(other.live_, false)),
      num_channels_(other.num_channels_),
      next_sample_(other.next_sample_),
      held_(std::exchange(other.held_, false)),
      held_record_(other.held_record_),
      invalid_(std::move(other.invalid_)) {}

DecodeRingReader& DecodeRingReader::operator=(DecodeRingReader&& other) noexcept {
  if (this != &other) {
    close();
    ring_ = std::move(other.ring_);
    live_ = std::exchange(other.live_, false);
    num_channels_ = other.num_channels_;
    next_sample_ = other.next_sample_;
    held_ = std::exchange(other.held_, false);
    held_record_ = other.held_record_;
    invalid_ = std::move(other.invalid_);
  }
  return *this;
}

DecodeRingReader::~DecodeRingReader() { close(); }

void DecodeRingReader::close() {
  if (live_) {
    ring_.close();
  }
}

DecodeRead DecodeRingReader::next(uint64_t deadline_ms) {
  if (!invalid_.empty()) {
    DecodeRead read;
    read.status = DecodeReadStatus::Invalid;
    read.error = invalid_;
    return read;
  }
  if (held_) {
    DecodeRead read;
    read.status = DecodeReadStatus::Record;
    read.record = held_record_;
    return read;
  }
  DecodeRead read = fetch(deadline_ms);
  if (read.status == DecodeReadStatus::Record) {
    held_ = true;
  }
  return read;
}

DecodeRead DecodeRingReader::take(uint64_t deadline_ms) {
  DecodeRead read;
  if (!invalid_.empty()) {
    read.status = DecodeReadStatus::Invalid;
    read.error = invalid_;
    return read;
  }
  if (held_) {
    read.status = DecodeReadStatus::Invalid;
    read.error = std::format("take() on decode ring {} while record from next() is held", inQuotes(ring_.name()));
    return read;
  }
  if (ring_.retainedSlots() >= ring_.slotCount()) {
    ring_.heartbeat();
    const br::Poll poll = ring_.peek();
    switch (poll.status) {
      case br::PollStatus::Ended:
        read.status = DecodeReadStatus::Ended;
        return read;
      case br::PollStatus::Failed:
        read.status = DecodeReadStatus::Failed;
        read.failed = ring_.failedRecord();
        return read;
      case br::PollStatus::Invalid:
        invalid_ = poll.error;
        read.status = DecodeReadStatus::Invalid;
        read.error = invalid_;
        return read;
      case br::PollStatus::Empty:
      case br::PollStatus::Chunk:
        read.status = DecodeReadStatus::WindowFull;
        return read;
    }
  }
  read = fetch(deadline_ms);
  if (read.status == DecodeReadStatus::Record) {
    if (auto moved = ring_.advance(); !moved) {
      invalid_ = moved.error();
      read = DecodeRead{};
      read.status = DecodeReadStatus::Invalid;
      read.error = invalid_;
      return read;
    }
    next_sample_ = held_record_.first_sample + held_record_.num_samples;
  }
  return read;
}

std::expected<void, std::string> DecodeRingReader::releaseSlotsBefore(uint64_t slot) {
  return ring_.releaseSlotsBefore(slot);
}

DecodeRead DecodeRingReader::fetch(uint64_t deadline_ms) {
  DecodeRead read;
  ring_.heartbeat();
  const br::Poll poll = ring_.wait(deadline_ms);
  switch (poll.status) {
    case br::PollStatus::Empty:
      read.status = DecodeReadStatus::Pending;
      return read;
    case br::PollStatus::Ended:
      read.status = DecodeReadStatus::Ended;
      return read;
    case br::PollStatus::Failed:
      read.status = DecodeReadStatus::Failed;
      read.failed = ring_.failedRecord();
      return read;
    case br::PollStatus::Invalid:
      invalid_ = poll.error;
      read.status = DecodeReadStatus::Invalid;
      read.error = invalid_;
      return read;
    case br::PollStatus::Chunk:
      break;
  }

  const br::ChunkHeader& h = poll.chunk.header;
  const std::string where = std::format("decode ring {}: record at sample {} ", inQuotes(ring_.name()),
                                        withThousands(h.first_sample_index));
  const auto refuse = [&](std::string what) {
    invalid_ = std::format("{}{}; nothing past it is read", where, std::move(what));
    read.status = DecodeReadStatus::Invalid;
    read.error = invalid_;
    return read;
  };
  if (h.capture_id != ring_.captureId()) {
    return refuse(std::format("belongs to job {}, not this ring's job {}", hexId(h.capture_id),
                              hexId(ring_.captureId())));
  }
  if (h.num_channels != num_channels_) {
    return refuse(std::format("carries {} channels; job binds {}", h.num_channels, num_channels_));
  }
  if (h.encoding != kRingEncodingChannelPlanes && h.encoding != kRingEncodingSkip) {
    return refuse(std::format("has encoding {}; decode job's ring carries channel planes ({}) and skip records ({}) "
                              "only", h.encoding, kRingEncodingChannelPlanes, kRingEncodingSkip));
  }
  if (h.num_samples == 0) {
    return refuse("has no samples");
  }
  const auto bytes = chunkPayloadBytes(h.encoding, h.num_channels, h.num_samples);
  if (!bytes || *bytes != h.payload_bytes) {
    return refuse(std::format(
        "carries {} payload bytes; {} samples of {}{}{}", withThousands(h.payload_bytes), withThousands(h.num_samples),
        h.num_channels,
        h.encoding == kRingEncodingSkip ? " channels as skip record take " : " channels as planes take ",
        bytes ? withThousands(*bytes) : bytes.error()));
  }
  if (h.first_sample_index > next_sample_) {
    return refuse(std::format("comes after sample {}: samples {} to {} are missing", withThousands(next_sample_),
                              withThousands(next_sample_), withThousands(h.first_sample_index - 1)));
  }
  if (h.first_sample_index < next_sample_) {
    return refuse(std::format("repeats samples already read: expected sample {}", withThousands(next_sample_)));
  }

  DecodeRecord& r = held_record_;
  r.kind = h.encoding == kRingEncodingSkip ? DecodeRecordKind::Skip : DecodeRecordKind::Planes;
  r.first_sample = h.first_sample_index;
  r.num_samples = h.num_samples;
  r.num_channels = h.num_channels;
  r.plane_stride = r.kind == DecodeRecordKind::Planes ? (h.num_samples + 63) / 64 * 8 : 0;
  r.payload = poll.chunk.payload;
  r.slot = ring_.readingSlot();
  read.status = DecodeReadStatus::Record;
  read.record = r;
  return read;
}

std::expected<void, std::string> DecodeRingReader::release() {
  if (!held_) {
    return std::unexpected(std::format("release on decode ring {} without record from next()", inQuotes(ring_.name())));
  }
  if (auto released = ring_.release(); !released) {
    return released;
  }
  held_ = false;
  next_sample_ = held_record_.first_sample + held_record_.num_samples;
  return {};
}

}
