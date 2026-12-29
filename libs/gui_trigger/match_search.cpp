/*
 * SPDX-License-Identifier: MIT
 */

#include "match_search.h"

#include <algorithm>
#include <format>
#include <new>
#include <utility>

#include "bound_row.h"
#include "decoder_stack.h"
#include "free_worker.h"
#include "trigger_json.h"
#include "trigger_sentence.h"

namespace bitoscope::gui_trigger {

using trigger_sentence::decoderName;

namespace {

using trigger_row::Problem;
using trigger_row::RowSpec;

bool triggeredBy(const std::optional<std::string>& captureTrigger, const RowSpec& row) {
  if (!captureTrigger) return false;
  const auto kept = trigger_file::parseTrigger(*captureTrigger);
  return kept && kept->row.steps == row.steps && kept->row.decoders == row.decoders &&
         std::ranges::equal(kept->row.lines, row.lines, {}, &trigger_row::Line::deviceChannel,
                            &trigger_row::Line::deviceChannel);
}

bool usesDecoder(const RowSpec& row, const DecoderKey& key) {
  return std::ranges::any_of(row.steps, [&](const trigger_row::Step& step) {
    return std::ranges::any_of(trigger_row::decodersIn(step), [&](trigger_row::DecoderId id) {
      return trigger_row::settingsOf(row, id) == key;
    });
  });
}

std::vector<uint32_t> rowsOfEverySourceThatSharesDecoding(const RowSpec& row, const trigger_row::BoundRow& bound,
                                                          const DecoderKey& key) {
  std::vector<uint32_t> rows;
  for (size_t source = 0; source < bound.sources.size(); ++source) {
    if (trigger_row::settingsOf(row, bound.sources[source].decoder) != key) continue;
    const auto more = trigger_row::rowsLookedAt(bound, static_cast<uint32_t>(source));
    rows.insert(rows.end(), more.begin(), more.end());
  }
  return rows;
}

}

uint64_t MatchSearch::Found::memoryBytes() const {
  return matches ? matches->samples.capacity() * sizeof(uint64_t) : 0;
}

MatchSearch::MatchSearch(OpenLines open, std::function<void(uint64_t)> released, std::function<void()> threadStart)
    : open_(std::move(open)), worker_(released, threadStart), decoding_(released, threadStart) {}

void MatchSearch::update(const MatchInput& input) {
  if (cacheOf_ && (cacheOf_->expired() || (input.capture && !cacheOf_->isOf(*input.capture)))) dropCache();
  const bool wanted = input.row && !input.row->steps.empty();
  const bool stale = !std::ranges::all_of(running_, [&](const DecoderKey& key) {
    return wanted && usesDecoder(*input.row, key);
  });
  if (stale || !input.capture || input.blocked) stopDecoding();
  collectDecoded();
  if (!wanted || !input.capture || !passesCheck(*input.row)) {
    forget();
    return;
  }
  if (!sameKey(input)) {
    forget();
    check(input);
    changedAt_ = input.now;
  }
  collect(input.viewFirst);
  if (state_ == MatchState::Ready &&
      std::ranges::any_of(found_->listed, [](const auto& items) { return items && items->gone(); })) {
    found_.reset();
    state_ = MatchState::Waiting;
    changedAt_ = input.now;
  }
  if (input.blocked) {
    if (state_ == MatchState::Searching) worker_.stop();
    if (state_ == MatchState::Searching || (state_ == MatchState::Items && bound_)) state_ = MatchState::Waiting;
    if (state_ == MatchState::Waiting) changedAt_ = input.now;
  } else if (state_ == MatchState::Waiting && input.now - changedAt_ >= kMatchSearchAfterChange) {
    gather(input);
  } else if (state_ == MatchState::Items && bound_ && (waits_ == ItemsWait::Lane || running_.empty())) {
    gather(input);
  }
}

void MatchSearch::cancel() {
  stopDecoding();
  if (state_ == MatchState::Searching) worker_.stop();
  const bool decoded = bound_ && !bound_->sources.empty();
  dropCache();
  if (state_ == MatchState::Searching || state_ == MatchState::Items ||
      (state_ == MatchState::Ready && decoded)) {
    found_.reset();
    state_ = MatchState::Waiting;
  }
}

MatchShown MatchSearch::shown(std::chrono::steady_clock::time_point now) const {
  MatchShown shown;
  shown.state = state_;
  shown.refusal = refusal_;
  const uint64_t samples = captureSearched_ ? captureSearched_->samples() : 0;
  if (state_ == MatchState::Searching && now - startedAt_ >= kMatchProgressShownAfter && samples != 0) {
    shown.percent = static_cast<uint32_t>(done_->load() * 100 / samples);
  }
  if (state_ == MatchState::Items && now - itemsSince_ >= kMatchProgressShownAfter) {
    shown.waits = waits_;
    shown.decoder = decoderShown_;
    if (waits_ == ItemsWait::Lane) shown.percent = lanePercent_;
    if (waits_ == ItemsWait::Decoding && samples != 0 && decodedSamples_) {
      shown.percent = static_cast<uint32_t>(decodedSamples_->load() * 100 / samples);
    }
  }
  if (state_ == MatchState::Ready) {
    shown.matches = &*found_->matches;
    shown.current = current_;
    shown.ownTriggerKeptTooLittle = ownTrigger_ && shown.matches->found == 0;
  }
  return shown;
}

std::optional<uint64_t> MatchSearch::step(bool forward, uint64_t viewFirst, uint64_t viewEnd) {
  if (state_ != MatchState::Ready) return std::nullopt;
  const std::vector<uint64_t>& samples = found_->matches->samples;
  if (samples.empty()) return std::nullopt;
  const size_t count = samples.size();
  size_t next = 0;
  if (current_ && samples[*current_] >= viewFirst && samples[*current_] < viewEnd) {
    next = (*current_ + (forward ? 1 : count - 1)) % count;
  } else if (forward) {
    const auto at = std::ranges::lower_bound(samples, viewFirst);
    next = at == samples.end() ? 0 : static_cast<size_t>(at - samples.begin());
  } else {
    const auto at = std::ranges::lower_bound(samples, viewEnd);
    next = at == samples.begin() ? count - 1 : static_cast<size_t>(at - samples.begin()) - 1;
  }
  current_ = next;
  return samples[next];
}

std::vector<std::shared_ptr<const trigger_row::StoredItems>> MatchSearch::items() const {
  if (!found_) return {};
  return found_->listed;
}

std::vector<uint64_t> MatchSearch::holding() const {
  std::vector<uint64_t> numbers = worker_.holding();
  const std::vector<uint64_t> decoding = decoding_.holding();
  numbers.insert(numbers.end(), decoding.begin(), decoding.end());
  return numbers;
}

uint64_t MatchSearch::memoryBytes() const {
  uint64_t bytes = found_ ? found_->memoryBytes() : 0;
  for (const CacheEntry& entry : cache_) {
    if (entry.items) bytes += entry.items->memoryBytes();
  }
  return bytes;
}

bool MatchSearch::passesCheck(const RowSpec& row) {
  if (!checked_ || checked_->row != row) checked_ = Checked{row, trigger_row::check(row).has_value()};
  return checked_->passes;
}

bool MatchSearch::sameKey(const MatchInput& input) const {
  return captureSearched_ && captureSearched_->isOf(*input.capture) && rowSearched_ == *input.row &&
         (input.row->decoders.empty() ||
          wordsSearched_ == (input.words ? std::optional(input.words->version()) : std::nullopt));
}

void MatchSearch::forget() {
  worker_.stop();
  rowSearched_.reset();
  captureSearched_.reset();
  wordsSearched_.reset();
  bound_.reset();
  vocabularies_.clear();
  refusal_.reset();
  found_.reset();
  current_.reset();
  state_ = MatchState::None;
  waits_ = ItemsWait::No;
}

void MatchSearch::stopDecoding() {
  if (running_.empty()) return;
  decoding_.stop();
  running_.clear();
}

void MatchSearch::dropCache() {
  stopDecoding();
  cache_.clear();
  cacheOf_.reset();
}

void MatchSearch::check(const MatchInput& input) {
  const RowSpec& row = *input.row;
  rowSearched_ = row;
  captureSearched_.emplace(*input.capture);
  wordsSearched_ = input.words ? std::optional(input.words->version()) : std::nullopt;
  state_ = MatchState::Problem;
  const bool decoded = std::ranges::any_of(row.steps, [](const auto& step) { return !decodersIn(step).empty(); });
  if (decoded) {
    if (!input.words) {
      state_ = MatchState::Items;
      waits_ = ItemsWait::Decoders;
      itemsSince_ = input.now;
      return;
    }
    const RowWords& words = input.words->words();
    for (size_t step = 0; step < row.steps.size(); ++step) {
      for (const trigger_row::DecoderId id : decodersIn(row.steps[step])) {
        if (words.problems[id].empty()) continue;
        refusal_ = Problem{step, words.problems[id]};
        return;
      }
    }
    vocabularies_ = words.vocabularies;
  }
  auto bound = trigger_row::bind(row, input.capture->channels, input.capture->rateMilliHz, vocabularies_);
  if (!bound) {
    refusal_ = bound.error();
    return;
  }
  bound_ = std::move(*bound);
  ownTrigger_ = triggeredBy(input.capture->triggerText, row);
  state_ = MatchState::Waiting;
}

void MatchSearch::waitForItems(ItemsWait waits, std::string decoder, std::chrono::steady_clock::time_point now) {
  if (state_ != MatchState::Items) itemsSince_ = now;
  state_ = MatchState::Items;
  waits_ = waits;
  decoderShown_ = std::move(decoder);
}

void MatchSearch::gather(const MatchInput& input) {
  const RowSpec& row = *rowSearched_;
  std::vector<std::shared_ptr<const trigger_row::StoredItems>> ready(bound_->sources.size());
  std::vector<std::shared_ptr<const void>> keep;
  std::vector<Decoding> jobs;
  std::optional<std::string> decoding;
  std::optional<std::string> lane;
  for (size_t i = 0; i < bound_->sources.size(); ++i) {
    const trigger_row::BoundSource& source = bound_->sources[i];
    const DecoderKey key = trigger_row::settingsOf(row, source.decoder);
    const std::vector<uint32_t> rows = rowsOfEverySourceThatSharesDecoding(row, *bound_, key);
    const std::string shownName = decoderName(row, source.decoder, vocabularies_);
    const auto kept = std::ranges::find_if(cache_, [&](const CacheEntry& entry) {
      return entry.key == key && std::ranges::all_of(rows, [&](uint32_t r) {
               return std::ranges::contains(entry.rows, r) || !std::ranges::contains(entry.incomplete, r);
             });
    });
    if (kept != cache_.end()) {
      if (!kept->failure.empty()) {
        refusal_ = Problem{std::nullopt, kept->failure};
        state_ = MatchState::Problem;
        return;
      }
      ready[i] = kept->items;
      continue;
    }
    if (std::ranges::contains(running_, key)) {
      decoding = shownName;
      continue;
    }
    ItemAnswer answer = input.items ? input.items(row, source, rows) : ItemAnswer{};
    switch (answer.from) {
      case ItemAnswer::From::Lane:
        ready[i] = std::move(answer.items);
        keep.push_back(std::move(answer.keep));
        break;
      case ItemAnswer::From::Waiting:
        lane = shownName;
        lanePercent_ = static_cast<uint32_t>(std::clamp(answer.percent, 0, 100));
        break;
      case ItemAnswer::From::Decoder:
        decoding = shownName;
        if (!std::ranges::contains(jobs, key, &Decoding::key)) jobs.push_back({key, rows, std::move(answer.load)});
        break;
      case ItemAnswer::From::Refused:
        refusal_ = Problem{std::nullopt, answer.refusal};
        state_ = MatchState::Problem;
        return;
    }
  }
  if (decoding) {
    if (running_.empty() && !jobs.empty()) decode(*input.capture, std::move(jobs));
    waitForItems(ItemsWait::Decoding, std::move(*decoding), input.now);
  } else if (lane) {
    waitForItems(ItemsWait::Lane, std::move(*lane), input.now);
  } else {
    start(*input.capture, std::move(ready), std::move(keep), input.now);
  }
}

MatchSearch::CacheEntry MatchSearch::decoded(const Decoding& job, const std::stop_token& stop,
                                             std::atomic<uint64_t>& done) {
  CacheEntry entry{job.key, job.rows};
  try {
    auto loaded = job.load(stop, [&done](uint64_t samples) { done.store(samples); });
    if (!loaded) {
      entry.failure = std::move(loaded.error());
      return entry;
    }
    entry.items = free_worker::sharedFreedElsewhere(
        std::make_unique<const trigger_row::ListedItems>(std::move(loaded->items)));
    entry.incomplete = std::move(loaded->incompleteRows);
  } catch (const std::bad_alloc&) {
    entry.failure = "not enough memory for decoded items";
  }
  return entry;
}

void MatchSearch::decode(const SearchedCapture& capture, std::vector<Decoding> jobs) {
  cacheOf_.emplace(capture);
  for (const Decoding& job : jobs) running_.push_back(job.key);
  decodedSamples_ = std::make_shared<std::atomic<uint64_t>>(0);
  decoding_.start([data = capture.data, jobs = std::move(jobs), done = decodedSamples_](const std::stop_token& stop) {
    std::vector<CacheEntry> made;
    for (const Decoding& job : jobs) {
      if (stop.stop_requested()) break;
      done->store(0);
      made.push_back(decoded(job, stop, *done));
    }
    return made;
  });
}

void MatchSearch::collectDecoded() {
  std::optional<std::vector<CacheEntry>> made = decoding_.take();
  if (!made || running_.empty()) return;
  running_.clear();
  for (CacheEntry& each : *made) {
    std::erase_if(cache_, [&](const CacheEntry& entry) { return entry.key == each.key; });
    cache_.push_back(std::move(each));
  }
}

void MatchSearch::start(const SearchedCapture& capture,
                        std::vector<std::shared_ptr<const trigger_row::StoredItems>> ready,
                        std::vector<std::shared_ptr<const void>> keep, std::chrono::steady_clock::time_point now) {
  if (!ready.empty()) cacheOf_.emplace(capture);
  done_ = std::make_shared<std::atomic<uint64_t>>(0);
  startedAt_ = now;
  state_ = MatchState::Searching;
  worker_.start([open = open_, capture, row = *bound_, done = done_, ready = std::move(ready),
                 keep = std::move(keep)](const std::stop_token& stop) mutable -> SharedFound {
    auto found = std::make_unique<Found>(std::unexpected(Problem{}), std::move(ready));
    try {
      const auto source = open(capture);
      trigger_row::FindMatchesOptions options;
      options.progress = [&done](uint64_t samples) { done->store(samples); };
      for (const auto& items : found->listed) options.items.push_back(items.get());
      if (source) {
        found->matches = trigger_row::findMatches(row, **source, options, stop);
      } else {
        found->matches = std::unexpected(Problem{std::nullopt, source.error()});
      }
    } catch (const std::bad_alloc&) {
      found->matches = std::unexpected(Problem{std::nullopt, "not enough memory to search capture"});
    }
    return free_worker::sharedFreedElsewhere(std::unique_ptr<const Found>(std::move(found)));
  });
}

void MatchSearch::collect(uint64_t viewFirst) {
  std::optional<SharedFound> taken = worker_.take();
  if (!taken || state_ != MatchState::Searching) return;
  if (!(*taken)->matches) {
    refusal_ = (*taken)->matches.error();
    state_ = MatchState::Problem;
    return;
  }
  found_ = std::move(*taken);
  state_ = MatchState::Ready;
  const std::vector<uint64_t>& samples = found_->matches->samples;
  if (samples.empty()) return;
  const auto at = std::ranges::lower_bound(samples, viewFirst);
  current_ = at == samples.end() ? 0 : static_cast<size_t>(at - samples.begin());
}

}
