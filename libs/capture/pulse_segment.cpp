/*
 * SPDX-License-Identifier: MIT
 */

#include "pulse_segment.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <format>
#include <new>

#include "run_segment.h"

namespace bitoscope::capture {

namespace {

static_assert(std::endian::native == std::endian::little, "samples are read as little-endian words");

constexpr size_t kWordBytes = sizeof(uint64_t);
constexpr uint64_t kWordSamples = 64;
constexpr uint64_t kSamplesPerByte = 8;

constexpr uint8_t kFirstTwoByteCode = 224;
constexpr uint8_t kWideCode = 255;
constexpr uint64_t kFirstWideLength = kFirstTwoByteCode + (uint64_t{kWideCode} - kFirstTwoByteCode) * 256;
constexpr size_t kWideLengthBytes = sizeof(uint32_t);
constexpr size_t kMostBytesOfWord = kWordSamples + kWideLengthBytes;

constexpr uint64_t allSamples(bool level) { return level ? ~uint64_t{0} : 0; }

inline uint8_t* putLength(uint8_t* out, uint64_t length) {
  if (length < kFirstTwoByteCode) {
    *out++ = static_cast<uint8_t>(length);
  } else if (length < kFirstWideLength) {
    const uint64_t above = length - kFirstTwoByteCode;
    *out++ = static_cast<uint8_t>(kFirstTwoByteCode + (above >> 8));
    *out++ = static_cast<uint8_t>(above);
  } else {
    const auto wide = static_cast<uint32_t>(length);
    *out++ = kWideCode;
    std::memcpy(out, &wide, sizeof wide);
    out += sizeof wide;
  }
  return out;
}

class PulseWriter {
 public:
  PulseWriter(std::span<uint8_t> room, size_t canonical_bytes, bool level)
      : begin_(room.data()), out_(begin_ + 1), most_(out_ + canonical_bytes), level_(level) {
    *begin_ = level ? 1 : 0;
  }

  bool level() const { return level_; }
  bool tooMany() const { return out_ > most_; }
  size_t size() const { return static_cast<size_t>(out_ - begin_); }

  void addSamples(uint64_t first_sample, uint64_t samples, uint64_t count) {
    uint64_t edges = samples ^ ((samples << 1) | (level_ ? 1u : 0u));
    if (count < kWordSamples) edges &= (uint64_t{1} << count) - 1;
    while (edges != 0) {
      addEdge(first_sample + static_cast<unsigned>(std::countr_zero(edges)));
      edges &= edges - 1;
    }
    level_ = ((samples >> (count - 1)) & 1u) != 0;
  }

  void addLevel(uint64_t first_sample, bool level) {
    if (level == level_) return;
    addEdge(first_sample);
    level_ = level;
  }

 private:
  void addEdge(uint64_t at) {
    out_ = putLength(out_, at - last_edge_);
    last_edge_ = at;
  }

  uint8_t* begin_;
  uint8_t* out_;
  const uint8_t* most_;
  uint64_t last_edge_ = 0;
  bool level_;
};

inline uint64_t loadSamples(const uint8_t* bytes, size_t count) {
  uint64_t samples = 0;
  std::memcpy(&samples, bytes, count);
  return samples;
}

uint64_t countEdges(std::span<const uint8_t> canonical) {
  uint64_t edges = 0;
  uint64_t last_level = canonical[0] & 1u;
  const size_t whole_bytes = canonical.size() / kWordBytes * kWordBytes;
  for (size_t at = 0; at < whole_bytes; at += kWordBytes) {
    const uint64_t samples = loadSamples(canonical.data() + at, kWordBytes);
    edges += static_cast<uint64_t>(std::popcount(samples ^ ((samples << 1) | last_level)));
    last_level = samples >> (kWordSamples - 1);
  }
  return edges;
}

bool hasMoreEdgesThanBytes(std::span<const uint8_t> canonical) {
  constexpr size_t kPartLookedAtFirst = 16;
  const std::span<const uint8_t> first = canonical.first(canonical.size() / kPartLookedAtFirst);
  return !first.empty() && countEdges(first) > first.size() && countEdges(canonical) > canonical.size();
}

inline bool takeLength(const uint8_t*& in, const uint8_t* end, uint64_t& length) {
  const uint8_t code = *in++;
  if (code < kFirstTwoByteCode) {
    length = code;
  } else if (code != kWideCode) {
    if (in == end) return false;
    length = kFirstTwoByteCode + (uint64_t{code} - kFirstTwoByteCode) * 256 + *in++;
  } else {
    if (static_cast<size_t>(end - in) < kWideLengthBytes) return false;
    uint32_t wide = 0;
    std::memcpy(&wide, in, sizeof wide);
    in += sizeof wide;
    length = wide;
  }
  return length != 0;
}

std::unexpected<std::string> pulsesDoNotFit(size_t canonical_bytes) {
  return std::unexpected(std::format("pulse segment is damaged: its pulses do not make {} bytes", canonical_bytes));
}

inline void fillLevel(uint8_t* out, uint64_t level_samples, size_t words) {
  constexpr size_t kWordsNotWorthCalling = 4;
  if (words <= kWordsNotWorthCalling) {
    for (size_t i = 0; i < words; ++i) std::memcpy(out + i * kWordBytes, &level_samples, kWordBytes);
  } else {
    std::memset(out, static_cast<int>(level_samples & 0xFF), words * kWordBytes);
  }
}

bool readFewPulses(std::span<const uint8_t> lengths, bool level, std::span<uint8_t> canonical) {
  const uint64_t samples = uint64_t{canonical.size()} * kSamplesPerByte;
  const uint8_t* in = lengths.data();
  const uint8_t* const end = in + lengths.size();
  uint8_t* const out = canonical.data();
  uint64_t rest = allSamples(level);
  uint64_t word_samples = rest;
  uint64_t at = 0;
  size_t word = 0;
  while (in != end) {
    uint64_t length = 0;
    if (!takeLength(in, end, length) || length >= samples - at) return false;
    at += length;
    const size_t edge_word = static_cast<size_t>(at / kWordSamples);
    if (edge_word != word) {
      std::memcpy(out + word * kWordBytes, &word_samples, kWordBytes);
      fillLevel(out + (word + 1) * kWordBytes, rest, edge_word - word - 1);
      word = edge_word;
      word_samples = rest;
    }
    word_samples ^= ~uint64_t{0} << (at % kWordSamples);
    rest = ~rest;
  }
  const size_t last_edge_byte = word * kWordBytes;
  const size_t bytes_of_word = (std::min)(kWordBytes, canonical.size() - last_edge_byte);
  std::memcpy(out + last_edge_byte, &word_samples, bytes_of_word);
  const size_t behind = last_edge_byte + bytes_of_word;
  std::memset(out + behind, static_cast<int>(rest & 0xFF), canonical.size() - behind);
  return true;
}

bool readManyPulsesOfWholeWords(std::span<const uint8_t> lengths, bool level, std::span<uint8_t> canonical) {
  const uint64_t samples = uint64_t{canonical.size()} * kSamplesPerByte;
  const uint8_t* in = lengths.data();
  const uint8_t* const end = in + lengths.size();
  uint8_t* const out = canonical.data();
  std::memset(out, 0, canonical.size());
  uint64_t at = 0;
  while (in != end) {
    uint64_t length = 0;
    if (!takeLength(in, end, length) || length >= samples - at) return false;
    at += length;
    uint8_t* const word = out + at / kWordSamples * kWordBytes;
    const uint64_t flipped = loadSamples(word, kWordBytes) ^ (~uint64_t{0} << (at % kWordSamples));
    std::memcpy(word, &flipped, kWordBytes);
  }
  uint64_t before = allSamples(level);
  for (uint8_t* word = out; word != out + canonical.size(); word += kWordBytes) {
    const uint64_t levels = loadSamples(word, kWordBytes) ^ before;
    std::memcpy(word, &levels, kWordBytes);
    before = allSamples((levels >> (kWordSamples - 1)) != 0);
  }
  return true;
}

struct UnpackRoom {
  bitoscope::host::ZstdUnpacker zstd;
  std::unique_ptr<uint8_t[]> pulses;
  size_t pulses_bytes = 0;
};

std::expected<UnpackRoom*, std::string> unpackRoomOfThread(size_t pulses_bytes) {
  thread_local std::unique_ptr<UnpackRoom> room;
  try {
    if (!room) {
      auto made = std::make_unique<UnpackRoom>();
      auto zstd = bitoscope::host::ZstdUnpacker::create();
      if (!zstd) return std::unexpected(zstd.error());
      made->zstd = std::move(*zstd);
      room = std::move(made);
    }
    if (room->pulses_bytes < pulses_bytes) {
      room->pulses = std::make_unique_for_overwrite<uint8_t[]>(pulses_bytes);
      room->pulses_bytes = pulses_bytes;
    }
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::format("out of memory unpacking segment of {} bytes", pulses_bytes));
  }
  return room.get();
}

}

size_t pulseRoomBytes(size_t canonical_bytes) { return canonical_bytes + 1 + kMostBytesOfWord; }

std::optional<size_t> writePulses(std::span<const uint8_t> canonical, std::span<uint8_t> room) {
  if (canonical.empty() || room.size() < pulseRoomBytes(canonical.size())) return std::nullopt;
  if (hasMoreEdgesThanBytes(canonical)) return std::nullopt;
  PulseWriter pulses(room, canonical.size(), (canonical[0] & 1u) != 0);
  constexpr size_t kStrideWords = 4;
  const size_t whole_words = canonical.size() / kWordBytes;
  for (size_t w = 0; w < whole_words;) {
    const uint64_t samples = loadSamples(canonical.data() + w * kWordBytes, kWordBytes);
    const uint64_t quiet = allSamples(pulses.level());
    if (samples == quiet) {
      for (++w; w + kStrideWords <= whole_words; w += kStrideWords) {
        std::array<uint64_t, kStrideWords> next;
        std::memcpy(next.data(), canonical.data() + w * kWordBytes, sizeof next);
        if (((next[0] ^ quiet) | (next[1] ^ quiet) | (next[2] ^ quiet) | (next[3] ^ quiet)) != 0) break;
      }
      continue;
    }
    pulses.addSamples(w * kWordSamples, samples, kWordSamples);
    if (pulses.tooMany()) return std::nullopt;
    ++w;
  }
  if (const size_t tail_bytes = canonical.size() % kWordBytes; tail_bytes != 0) {
    pulses.addSamples(whole_words * kWordSamples, loadSamples(canonical.data() + whole_words * kWordBytes, tail_bytes),
                      tail_bytes * kSamplesPerByte);
    if (pulses.tooMany()) return std::nullopt;
  }
  return pulses.size();
}

std::expected<std::optional<size_t>, std::string> writePulsesOfRuns(std::span<const uint8_t> runs,
                                                                    size_t canonical_bytes, std::span<uint8_t> room) {
  if (canonical_bytes == 0 || room.size() < pulseRoomBytes(canonical_bytes)) return std::nullopt;
  const auto held = measureRunSegment(runs);
  if (!held) return std::unexpected(held.error());
  if (*held != canonical_bytes) {
    return std::unexpected(std::format("run segment holds {} bytes, {} expected", *held, canonical_bytes));
  }
  std::optional<PulseWriter> pulses;
  uint64_t sample = 0;
  RunToken token;
  for (size_t at = 0; at < runs.size();) {
    const auto next = readRunToken(runs, at, token);
    if (!next) return std::unexpected(next.error());
    at = *next;
    if (token.count == 0) continue;
    if (!pulses) pulses.emplace(room, canonical_bytes, ((token.literal ? token.bytes[0] : token.value) & 1u) != 0);
    if (token.literal) {
      for (size_t from = 0; from < token.bytes.size(); from += kWordBytes) {
        const size_t bytes = (std::min)(kWordBytes, token.bytes.size() - from);
        pulses->addSamples(sample + from * kSamplesPerByte, loadSamples(token.bytes.data() + from, bytes),
                           bytes * kSamplesPerByte);
        if (pulses->tooMany()) return std::nullopt;
      }
    } else if (token.value == kRunTagZero || token.value == kRunTagOne) {
      pulses->addLevel(sample, token.value == kRunTagOne);
      if (pulses->tooMany()) return std::nullopt;
    } else {
      for (uint64_t i = 0; i < token.count; ++i) {
        pulses->addSamples(sample + i * kSamplesPerByte, token.value, kSamplesPerByte);
        if (pulses->tooMany()) return std::nullopt;
      }
    }
    sample += token.count * kSamplesPerByte;
  }
  return pulses->size();
}

std::expected<void, std::string> readPulses(std::span<const uint8_t> pulses, std::span<uint8_t> canonical) {
  if (pulses.empty() || pulses[0] > 1 || canonical.empty()) return pulsesDoNotFit(canonical.size());
  constexpr size_t kBytesPerPulseWhenFew = 16;
  const bool level = pulses[0] != 0;
  const std::span<const uint8_t> lengths = pulses.subspan(1);
  const bool many = lengths.size() > canonical.size() / kBytesPerPulseWhenFew && canonical.size() % kWordBytes == 0;
  const bool read =
      many ? readManyPulsesOfWholeWords(lengths, level, canonical) : readFewPulses(lengths, level, canonical);
  if (!read) return pulsesDoNotFit(canonical.size());
  return {};
}

uint64_t PulseSegmentPacker::memoryBytes(size_t max_canonical_bytes) {
  return uint64_t{pulseRoomBytes(max_canonical_bytes)} +
         bitoscope::host::ZstdPacker::memoryBytes(pulseRoomBytes(max_canonical_bytes));
}

std::expected<PulseSegmentPacker, std::string> PulseSegmentPacker::create(size_t max_canonical_bytes) {
  PulseSegmentPacker packer;
  packer.pulses_bytes_ = pulseRoomBytes(max_canonical_bytes);
  auto zstd = bitoscope::host::ZstdPacker::create(packer.pulses_bytes_);
  if (!zstd) return std::unexpected(zstd.error());
  packer.zstd_ = std::move(*zstd);
  try {
    packer.pulses_ = std::make_unique_for_overwrite<uint8_t[]>(packer.pulses_bytes_);
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::format("out of memory allocating {} bytes for pulses", packer.pulses_bytes_));
  }
  return packer;
}

std::expected<std::optional<size_t>, std::string> PulseSegmentPacker::packIfFits(std::span<const uint8_t> canonical,
                                                                                 std::span<uint8_t> dst) {
  const std::span<uint8_t> room(pulses_.get(), pulses_bytes_);
  const std::optional<size_t> pulses = writePulses(canonical, room);
  if (!pulses) return std::nullopt;
  return zstd_.packIfFits(room.first(*pulses), dst);
}

std::expected<std::optional<size_t>, std::string> PulseSegmentPacker::packRunsIfFits(std::span<const uint8_t> runs,
                                                                                     size_t canonical_bytes,
                                                                                     std::span<uint8_t> dst) {
  const std::span<uint8_t> room(pulses_.get(), pulses_bytes_);
  const auto pulses = writePulsesOfRuns(runs, canonical_bytes, room);
  if (!pulses) return std::unexpected(pulses.error());
  if (!*pulses) return std::nullopt;
  return zstd_.packIfFits(room.first(**pulses), dst);
}

std::expected<void, std::string> decodePulseSegment(std::span<const uint8_t> stored, std::span<uint8_t> canonical) {
  auto room = unpackRoomOfThread(pulseRoomBytes(canonical.size()));
  if (!room) return std::unexpected(room.error());
  const std::span<uint8_t> pulses((*room)->pulses.get(), (*room)->pulses_bytes);
  const auto unpacked = (*room)->zstd.unpack(stored, pulses);
  if (!unpacked) return std::unexpected(unpacked.error());
  return readPulses(pulses.first(*unpacked), canonical);
}

}
