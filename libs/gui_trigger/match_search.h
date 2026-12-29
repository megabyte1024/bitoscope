/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

#include "capture_worker.h"
#include "decoder_stack.h"
#include "listed_items.h"
#include "loaded_items.h"
#include "row_search.h"
#include "row_spec.h"
#include "row_words.h"
#include "searched_capture.h"

namespace bitoscope::gui_trigger {

inline constexpr std::chrono::milliseconds kMatchSearchAfterChange{300};
inline constexpr std::chrono::milliseconds kMatchProgressShownAfter{500};

using ItemLoad = std::function<std::expected<trigger_items::LoadedItems, std::string>(
    const std::stop_token& stop, const std::function<void(uint64_t samplesDone)>& progress)>;

struct ItemAnswer {
  enum class From { Lane, Waiting, Decoder, Refused };
  From from = From::Refused;
  int percent = 0;
  ItemLoad load{};
  std::shared_ptr<const trigger_row::StoredItems> items{};
  std::shared_ptr<const void> keep{};
  std::string refusal{};
};

using ItemSupply = std::function<ItemAnswer(const trigger_row::RowSpec& row, const trigger_row::BoundSource& source,
                                            std::span<const uint32_t> rows)>;

struct MatchInput {
  const trigger_row::RowSpec* row = nullptr;
  const SearchedCapture* capture = nullptr;
  bool blocked = false;
  uint64_t viewFirst = 0;
  std::chrono::steady_clock::time_point now{};
  const RowWordsCache* words = nullptr;
  ItemSupply items{};
};

enum class MatchState { None, Problem, Waiting, Items, Searching, Ready };

enum class ItemsWait { No, Decoders, Lane, Decoding };

using DecoderKey = trigger_row::StackSettings;

struct MatchShown {
  MatchState state = MatchState::None;
  std::optional<trigger_row::Problem> refusal;
  std::optional<uint32_t> percent;
  ItemsWait waits = ItemsWait::No;
  std::string decoder{};
  const trigger_row::Matches* matches = nullptr;
  std::optional<size_t> current;
  bool ownTriggerKeptTooLittle = false;
};

class MatchSearch {
 public:
  explicit MatchSearch(OpenLines open, std::function<void(uint64_t search)> released = {},
                       std::function<void()> threadStart = {});

  void update(const MatchInput& input);
  void cancel();

  MatchShown shown(std::chrono::steady_clock::time_point now) const;
  const trigger_row::BoundRow* row() const { return bound_ ? &*bound_ : nullptr; }
  std::optional<uint64_t> step(bool forward, uint64_t viewFirst, uint64_t viewEnd);
  std::vector<std::shared_ptr<const trigger_row::StoredItems>> items() const;

  bool needsPolling() const {
    return state_ == MatchState::Waiting || state_ == MatchState::Items || state_ == MatchState::Searching;
  }
  std::vector<uint64_t> holding() const;
  uint64_t memoryBytes() const;

 private:
  struct Found {
    std::expected<trigger_row::Matches, trigger_row::Problem> matches;
    std::vector<std::shared_ptr<const trigger_row::StoredItems>> listed;
    uint64_t memoryBytes() const;
  };
  using SharedFound = std::shared_ptr<const Found>;
  struct Decoding {
    DecoderKey key;
    std::vector<uint32_t> rows;
    ItemLoad load;
  };
  struct CacheEntry {
    DecoderKey key;
    std::vector<uint32_t> rows;
    std::shared_ptr<const trigger_row::ListedItems> items{};
    std::vector<uint32_t> incomplete{};
    std::string failure{};
  };

  struct Checked {
    trigger_row::RowSpec row;
    bool passes = false;
  };

  bool passesCheck(const trigger_row::RowSpec& row);
  bool sameKey(const MatchInput& input) const;
  void forget();
  void check(const MatchInput& input);
  void gather(const MatchInput& input);
  void waitForItems(ItemsWait waits, std::string decoder, std::chrono::steady_clock::time_point now);
  void decode(const SearchedCapture& capture, std::vector<Decoding> jobs);
  static CacheEntry decoded(const Decoding& job, const std::stop_token& stop, std::atomic<uint64_t>& done);
  void collectDecoded();
  void stopDecoding();
  void dropCache();
  void start(const SearchedCapture& capture, std::vector<std::shared_ptr<const trigger_row::StoredItems>> ready,
             std::vector<std::shared_ptr<const void>> keep, std::chrono::steady_clock::time_point now);
  void collect(uint64_t viewFirst);

  OpenLines open_;

  std::optional<Checked> checked_;
  std::optional<trigger_row::RowSpec> rowSearched_;
  std::optional<CaptureKey> captureSearched_;
  std::optional<uint64_t> wordsSearched_;
  std::optional<trigger_row::BoundRow> bound_;
  std::vector<trigger_items::Vocabulary> vocabularies_;
  MatchState state_ = MatchState::None;
  std::optional<trigger_row::Problem> refusal_;
  SharedFound found_;
  std::optional<size_t> current_;
  bool ownTrigger_ = false;
  std::chrono::steady_clock::time_point changedAt_{};
  std::chrono::steady_clock::time_point startedAt_{};
  std::chrono::steady_clock::time_point itemsSince_{};
  std::shared_ptr<std::atomic<uint64_t>> done_;
  std::shared_ptr<std::atomic<uint64_t>> decodedSamples_;
  ItemsWait waits_ = ItemsWait::No;
  std::string decoderShown_;
  uint32_t lanePercent_ = 0;
  std::optional<CaptureKey> cacheOf_;
  std::vector<CacheEntry> cache_;
  std::vector<DecoderKey> running_;

  CaptureWorker<SharedFound> worker_;
  CaptureWorker<std::vector<CacheEntry>> decoding_;
};

}
