/*
 * SPDX-License-Identifier: MIT
 */

#include "row_search.h"

#include <algorithm>
#include <bit>
#include <format>
#include <limits>
#include <new>

namespace bitoscope::trigger_row {

using words::Word;

namespace {

constexpr uint64_t kWordSamples = RowEngine::kWindowUnitSamples;

class MatchList {
 public:
  MatchList(Matches& matches, size_t mostListed, uint64_t samples, const std::function<void(uint64_t)>& match)
      : matches_(matches), mostListed_(mostListed), match_(match) {
    const uint64_t roomSoThatAddNeverAllocates = (std::min)(uint64_t{mostListed}, samples / 2 + 1);
    matches_.samples.reserve(static_cast<size_t>(roomSoThatAddNeverAllocates));
  }

  void add(const RowEngine::LastStepWords& part) {
    for (uint64_t at = 0; at < part.samples; at += kWordSamples) {
      const auto end = static_cast<unsigned>((std::min)(part.samples - at, kWordSamples));
      const Word word = part.words[at / kWordSamples] & words::below(end);
      if (word != 0) addWord(word, part.firstSample + at);
    }
  }

 private:
  void addWord(Word word, uint64_t base) {
    Word starts = word & ~(word << 1);
    if (afterLastCompletion_ == base) starts &= ~Word{1};
    afterLastCompletion_ = base + kWordSamples - static_cast<unsigned>(std::countl_zero(word));
    matches_.found += static_cast<uint64_t>(std::popcount(starts));
    for (; starts != 0; starts &= starts - 1) {
      if (!match_ && matches_.samples.size() >= mostListed_) return;
      const uint64_t sample = base + static_cast<unsigned>(std::countr_zero(starts));
      if (match_) match_(sample);
      if (matches_.samples.size() < mostListed_) matches_.samples.push_back(sample);
    }
  }

  Matches& matches_;
  size_t mostListed_;
  const std::function<void(uint64_t)>& match_;
  uint64_t afterLastCompletion_ = (std::numeric_limits<uint64_t>::max)();
};

std::expected<Matches, Problem> search(const BoundRow& row, const LineSource& source,
                                       const FindMatchesOptions& options, const std::stop_token& stop) {
  auto engine = RowEngine::create(row, options.mostKeptBytes);
  if (!engine) return std::unexpected(Problem{std::nullopt, engine.error()});
  if (const size_t i = options.items.size(); i < row.sources.size()) {
    return std::unexpected(
        Problem{std::nullopt, std::format("items of decoder '{}' are missing", row.sources[i].name)});
  }
  const uint64_t total = source.samples();
  Matches matches;
  MatchList list(matches, options.mostListed, total, options.match);
  const RowEngine::Completed completed = [&list](const RowEngine::LastStepWords& part) { list.add(part); };

  const std::span<const uint32_t> places = engine->lines();
  const auto pieceBytes = static_cast<size_t>(((std::min)(total, kMostPieceSamples) + 7) / 8);
  std::vector<std::vector<uint8_t>> bytes(places.size(), std::vector<uint8_t>(pieceBytes));
  std::vector<std::span<const uint8_t>> lines(places.size());
  std::vector<trigger_items::SourceNews> news(row.sources.size());

  for (uint64_t done = 0; done < total;) {
    if (stop.stop_requested()) return std::unexpected(Problem{std::nullopt, "search was stopped"});
    const uint64_t suggested = std::clamp(source.pieceSamples(done), kWordSamples, kMostPieceSamples);
    const uint64_t samples = (std::min)(suggested / kWordSamples * kWordSamples, total - done);
    for (size_t i = 0; i < places.size(); ++i) {
      const std::span<uint8_t> line = std::span(bytes[i]).first(static_cast<size_t>((samples + 7) / 8));
      if (auto read = source.read(places[i], done, line); !read) {
        return std::unexpected(Problem{std::nullopt, std::move(read.error())});
      }
      lines[i] = line;
    }
    for (size_t i = 0; i < news.size(); ++i) {
      auto ending = options.items[i]->itemsEndingIn(done, samples);
      if (!ending) return std::unexpected(Problem{std::nullopt, std::move(ending.error())});
      news[i] = *std::move(ending);
      news[i].knownTo = done + samples;
    }
    if (auto scanned = engine->scanAll(lines, done, samples, completed, news); !scanned) {
      return std::unexpected(std::move(scanned.error()));
    }
    done += samples;
    if (options.progress) options.progress(done);
  }
  matches.reached.assign(engine->reached().begin(), engine->reached().end());
  return matches;
}

}

std::expected<Matches, Problem> findMatches(const BoundRow& row, const LineSource& source,
                                            const FindMatchesOptions& options, std::stop_token stop) {
  try {
    return search(row, source, options, stop);
  } catch (const std::bad_alloc&) {
    return std::unexpected(Problem{std::nullopt, "not enough memory to search capture"});
  }
}

}
