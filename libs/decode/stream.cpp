/*
 * SPDX-License-Identifier: MIT
 */

#include "stream.h"

#include <format>
#include <utility>

#include "numbers_as_text.h"

namespace bitoscope::decode {

using display_text::withThousands;

std::string_view streamTypeName(StreamType type) {
  switch (type) {
    case StreamType::Words: return "words";
    case StreamType::SpiTransfers: return "spi-transfers";
    case StreamType::Packets: return "packets";
  }
  return "unknown";
}

bool kindBelongs(StreamType type, uint32_t kind) {
  switch (type) {
    case StreamType::Words: return kind == kKindData || kind == kKindBoundary;
    case StreamType::SpiTransfers:
      return kind == kKindData || kind == kKindBoundary || kind == kKindBegin || kind == kKindPart;
    case StreamType::Packets: return kind == kKindData || kind == kKindBoundary || kind == kKindBegin;
  }
  return false;
}

namespace {

std::string itemOf(std::string_view output, const StreamItem& item) {
  return std::format("output '{}': item [{}, {})", output, withThousands(item.begin), withThousands(item.end));
}

std::string notInside(std::string_view output, const StreamItem& item, uint64_t samples) {
  return std::format("{} is not inside capture's {} samples", itemOf(output, item), withThousands(samples));
}

bool fits(uint64_t value, uint32_t width) { return width >= 64 || (value >> width) == 0; }

constexpr uint32_t kWidthWithIo2AndIo3 = 8;
constexpr uint64_t kIo2Bits = 0xFFull << 8;
constexpr uint64_t kIo3Bits = 0xFFull << 40;
constexpr uint64_t kPartClocks = 0xFFull << 16;

bool valueFits(StreamType type, uint32_t width, const StreamItem& item) {
  if (type != StreamType::SpiTransfers) return fits(item.value, width);
  uint64_t ofMosiAndMiso = item.value;
  if (width == kWidthWithIo2AndIo3) {
    if ((item.flags & kFlagIo2) != 0) ofMosiAndMiso &= ~kIo2Bits;
    if ((item.flags & kFlagIo3) != 0) ofMosiAndMiso &= ~kIo3Bits;
    if (item.kind == kKindPart) ofMosiAndMiso &= ~kPartClocks;
  }
  return fits(ofMosiAndMiso & 0xFFFF'FFFFu, width) && fits(ofMosiAndMiso >> 32, width);
}

}

StreamGuard::StreamGuard(uint64_t sample_count, std::vector<GuardedOutput> outputs)
    : sample_count_(sample_count),
      outputs_(std::move(outputs)),
      last_begin_(outputs_.size(), 0),
      seen_(outputs_.size(), false) {}

bool StreamGuard::admitOutput(uint32_t output) {
  if (!error_.empty()) return false;
  if (output >= outputs_.size()) {
    error_ = std::format("stream output {} is not one this decoder declared", output);
    return false;
  }
  if (!outputs_[output].wanted) {
    error_ = std::format("output '{}' was not asked for", outputs_[output].name);
    return false;
  }
  return true;
}

bool StreamGuard::admitItem(uint32_t output, const StreamItem& item) {
  if (std::string refusal = check(output, item); !refusal.empty()) {
    error_ = std::move(refusal);
    return false;
  }
  last_begin_[output] = item.begin;
  seen_[output] = true;
  if (item.end > furthest_.end) {
    furthest_ = item;
    furthest_output_ = output;
  }
  return true;
}

bool StreamGuard::endsWithin(uint64_t samples) {
  if (!error_.empty()) return false;
  if (furthest_.end <= samples) return true;
  error_ = notInside(outputs_[furthest_output_].name, furthest_, samples);
  return false;
}

GuardedStreamSink::GuardedStreamSink(StreamSink& out, uint64_t sample_count, std::vector<GuardedOutput> outputs)
    : out_(out), guard_(sample_count, std::move(outputs)) {}

void GuardedStreamSink::add(uint32_t output, std::span<const StreamItem> batch) {
  if (!guard_.admitOutput(output)) return;
  for (std::size_t i = 0; i < batch.size(); ++i) {
    if (!guard_.admitItem(output, batch[i])) {
      if (i > 0) out_.add(output, batch.subspan(0, i));
      return;
    }
  }
  out_.add(output, batch);
}

std::string StreamGuard::check(uint32_t output, const StreamItem& item) const {
  const GuardedOutput& o = outputs_[output];
  if (!kindBelongs(o.type, item.kind)) {
    return std::format("{} has kind {}, which {} does not have", itemOf(o.name, item), item.kind, streamTypeName(o.type));
  }
  if (item.begin >= item.end) {
    return std::format("{} is empty or reversed", itemOf(o.name, item));
  }
  if (item.end > sample_count_) return notInside(o.name, item, sample_count_);
  if (seen_[output] && item.begin < last_begin_[output]) {
    return std::format("{} begins before previous item's begin {}", itemOf(o.name, item),
                       withThousands(last_begin_[output]));
  }
  if ((item.kind == kKindData || item.kind == kKindPart) && !valueFits(o.type, o.width, item)) {
    return std::format("{} has value 0x{:X}, wider than {} bits", itemOf(o.name, item), item.value, o.width);
  }
  return {};
}

VectorStreamInput::VectorStreamInput(std::span<const StreamItem> items) : items_(items) {}

std::optional<StreamItem> VectorStreamInput::next() {
  if (read_ == items_.size()) return std::nullopt;
  return items_[read_++];
}

namespace {

std::string describe(StreamType type, uint32_t width) {
  if (width == 0) return std::string(streamTypeName(type));
  return std::format("{}-bit {}", width, streamTypeName(type));
}

}

std::expected<void, std::string> checkBinding(std::string_view reader, const InputSpec& input,
                                              std::string_view source, const OutputSpec& output,
                                              uint32_t width, std::string_view width_note) {
  if (input.type == output.type && (input.width == 0 || input.width == width)) return {};
  std::string message = std::format("{} reads {}; {} carries {}", reader, describe(input.type, input.width),
                                    source, describe(output.type, width));
  if (!width_note.empty()) message += std::format(" ({})", width_note);
  return std::unexpected(std::move(message));
}

}
