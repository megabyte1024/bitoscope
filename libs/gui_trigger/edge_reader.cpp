/*
 * SPDX-License-Identifier: MIT
 */

#include "edge_reader.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <span>
#include <utility>

namespace bitoscope::gui_trigger {

namespace {

constexpr uint64_t kWordSamples = 64;
constexpr uint64_t kWordBytes = 8;

}

EdgeReader::EdgeReader(const trigger_row::LineSource& source, uint32_t place, std::stop_token stop)
    : source_(source), place_(place), stop_(std::move(stop)) {}

std::expected<void, TakeRefusal> EdgeReader::load(uint64_t firstWord, uint64_t words) {
  if (stop_.stop_requested()) return std::unexpected(TakeRefusal{TakeRefusal::Reason::Stopped, 0, {}});
  bytes_.assign(static_cast<size_t>(words * kWordBytes), 0);
  firstWord_ = firstWord;
  const uint64_t first = firstWord * kWordSamples;
  const uint64_t samples = (std::min)(words * kWordSamples, source_.samples() - first);
  const std::span<uint8_t> packed = std::span(bytes_).first(static_cast<size_t>((samples + 7) / 8));
  if (auto read = source_.read(place_, first, packed); !read) {
    return std::unexpected(TakeRefusal{TakeRefusal::Reason::NotRead, 0, std::move(read.error())});
  }
  return {};
}

uint64_t EdgeReader::wordsAtOnce(uint64_t firstWord) const {
  const uint64_t piece = source_.pieceSamples(firstWord * kWordSamples);
  return std::clamp(piece, kWordSamples, trigger_row::kMostPieceSamples) / kWordSamples;
}

uint64_t EdgeReader::wordAt(uint64_t word) const {
  uint64_t value = 0;
  for (uint64_t i = 0; i < kWordBytes; ++i) {
    value |= uint64_t{bytes_[static_cast<size_t>((word - firstWord_) * kWordBytes + i)]} << (8 * i);
  }
  return value;
}

uint64_t EdgeReader::edgeWord(uint64_t word, std::optional<bool> highBefore) const {
  const uint64_t now = wordAt(word);
  uint64_t before = now & 1;
  if (word != firstWord_) {
    before = wordAt(word - 1) >> (kWordSamples - 1);
  } else if (highBefore) {
    before = *highBefore ? 1 : 0;
  }
  return now ^ ((now << 1) | before);
}

std::expected<bool, TakeRefusal> EdgeReader::levelAt(uint64_t sample) {
  if (auto loaded = load(sample / kWordSamples, 1); !loaded) return std::unexpected(loaded.error());
  return ((bytes_[static_cast<size_t>(sample % kWordSamples / 8)] >> (sample % 8)) & 1) != 0;
}

std::expected<void, TakeRefusal> EdgeReader::edges(uint64_t first, uint64_t last, const GoesOn& found,
                                                   const Progress& progress) {
  first = (std::max)(first, uint64_t{1});
  if (source_.samples() == 0) return {};
  last = (std::min)(last, source_.samples() - 1);
  if (first > last) return {};
  std::optional<bool> highBefore;
  uint64_t from = first;
  for (uint64_t firstWord = (first - 1) / kWordSamples; firstWord <= last / kWordSamples;) {
    const uint64_t words = (std::min)(wordsAtOnce(firstWord), last / kWordSamples - firstWord + 1);
    if (auto loaded = load(firstWord, words); !loaded) return loaded;
    const uint64_t endWord = firstWord + words;
    const uint64_t end = (std::min)(endWord * kWordSamples, last + 1);
    for (uint64_t word = firstWord; word < endWord; ++word) {
      uint64_t bits = edgeWord(word, highBefore);
      const uint64_t base = word * kWordSamples;
      if (from >= base + kWordSamples) continue;
      if (from > base) bits &= ~uint64_t{0} << (from - base);
      if (end - base < kWordSamples) bits &= (uint64_t{1} << (end - base)) - 1;
      for (; bits != 0; bits &= bits - 1) {
        const auto bit = static_cast<uint64_t>(std::countr_zero(bits));
        if (!found({base + bit, ((wordAt(word) >> bit) & 1) != 0})) return {};
      }
    }
    if (progress && end > from) progress(end - from);
    from = (std::max)(from, end);
    highBefore = (wordAt(endWord - 1) >> (kWordSamples - 1)) != 0;
    firstWord = endWord;
  }
  return {};
}

std::expected<std::optional<uint64_t>, TakeRefusal> EdgeReader::lastEdgeUpTo(uint64_t sample) {
  std::optional<bool> highAfter;
  for (uint64_t endWord = sample / kWordSamples + 1; endWord > 0;) {
    const uint64_t firstWord = endWord - (std::min)(wordsAtOnce(endWord - 1), endWord);
    if (auto loaded = load(firstWord, endWord - firstWord); !loaded) return std::unexpected(loaded.error());
    const bool highAtEnd = (wordAt(endWord - 1) >> (kWordSamples - 1)) != 0;
    if (highAfter && *highAfter != highAtEnd) return endWord * kWordSamples;
    for (uint64_t word = endWord; word-- > firstWord;) {
      uint64_t bits = edgeWord(word, std::nullopt);
      const uint64_t base = word * kWordSamples;
      if (sample - base < kWordSamples - 1 && sample >= base) bits &= (uint64_t{2} << (sample - base)) - 1;
      if (bits != 0) return base + kWordSamples - 1 - static_cast<uint64_t>(std::countl_zero(bits));
    }
    highAfter = (wordAt(firstWord) & 1) != 0;
    endWord = firstWord;
  }
  return std::nullopt;
}

}
