/*
 * SPDX-License-Identifier: MIT
 */

#include "trigger_search.h"

#include <algorithm>
#include <format>
#include <limits>
#include <new>

#include "run_segment.h"
#include "triggered_window.h"

namespace bitoscope::capture {

namespace {

std::expected<void, std::string> checkPlanHolds(const CapturePlan& plan, const trigger::TriggerRequest& request,
                                                uint64_t oldest_hit) {
  const uint64_t window = plan.samplesPerWindow();
  const uint64_t pre = request.pre_trigger_samples;
  const uint64_t post = request.post_trigger_samples;
  const auto minimum = triggeredPlanSamples(pre, post, oldest_hit, window);
  if (!minimum) {
    return std::unexpected(std::format(
        "trigger asks for {} samples before and {} after and may come {} samples late, which with one-window ({} "
        "samples) front-offset margin overflows 64-bit total",
        pre, post, oldest_hit, window));
  }
  if (plan.totalSamples() < *minimum) {
    return std::unexpected(std::format(
        "capture plan holds {} samples, but trigger asking for {} ({} before "
        "trigger and {} after, known up to {} samples late) needs at least {}: plan must reserve one whole window of "
        "{} samples beyond pre + post as margin, because store keeps whole windows and "
        "so starts up to window before T - pre, and without room last "
        "post-trigger samples that were asked for would not fit",
        plan.totalSamples(), pre + post, pre, post, oldest_hit, *minimum, window));
  }
  return {};
}

}

std::expected<TriggerSearch, std::string> TriggerSearch::create(const trigger::TriggerRequest& request, TriggerSearchSetup setup,
                                                                const CapturePlan& plan) {
  if (setup.device_channels.size() != plan.channels()) {
    return std::unexpected(std::format("trigger needs numbers of {} captured channels, not {}", plan.channels(),
                                       setup.device_channels.size()));
  }
  if (auto usable = checkTriggeredWindow(plan.samplesPerWindow()); !usable) return std::unexpected(usable.error());
  const uint64_t window = plan.samplesPerWindow();
  const uint64_t oldest_hit = oldestHitSamples(setup.lag_samples, plan.samplesPerWindow());
  if (auto holds = checkPlanHolds(plan, request, oldest_hit); !holds) return std::unexpected(holds.error());

  auto bound = trigger_row::bind(request.row, setup.device_channels, plan.sampleRateMilliHz(), request.vocabularies);
  if (!bound) return std::unexpected(trigger_row::problemText(bound.error()));
  if (bound->sources.size() != setup.sources.size()) {
    return std::unexpected(std::format("trigger waits for {} decoders, but capture was given {}", bound->sources.size(),
                                       setup.sources.size()));
  }
  const size_t kept = setup.kept_bytes_for_test.value_or(trigger_row::mostKeptBytes(*bound, setup.lag_samples + window));
  auto engine = trigger_row::RowEngine::create(std::move(*bound), kept, setup.lag_samples);
  if (!engine) return std::unexpected(engine.error());
  const auto captured = [&](uint32_t place) { return place < plan.channels(); };
  for (size_t i = 0; i < setup.sources.size(); ++i) {
    const auto& source = setup.sources[i];
    if (source == nullptr || !std::ranges::all_of(source->places(), captured)) {
      return std::unexpected(std::format("decoder {} of trigger reads lines that are not captured", i + 1));
    }
  }
  engine->armFrom(request.pre_trigger_samples);
  const uint64_t until_window_of_hit_ends = window;
  return TriggerSearch(std::move(*engine), std::move(setup.sources), plan,
                       request.pre_trigger_samples + oldest_hit + until_window_of_hit_ends, request.timeout_s);
}

TriggerSearch::TriggerSearch(trigger_row::RowEngine engine, std::vector<std::shared_ptr<trigger_items::ItemSource>> sources,
                             const CapturePlan& plan, uint64_t history_samples, uint64_t timeout_s)
    : engine_(std::move(engine)), engine_lines_(engine_.lines().size()), sources_(std::move(sources)),
      source_news_(sources_.size()), lines_read_(engine_.lines().begin(), engine_.lines().end()), plan_(plan),
      history_samples_(history_samples), timeout_s_(timeout_s) {
  for (const auto& source : sources_) {
    source_lines_.emplace_back(source->places().size());
    for (const uint32_t place : source->places()) {
      if (!std::ranges::contains(lines_read_, place)) lines_read_.push_back(place);
    }
  }
}

uint64_t TriggerSearch::searchedMs(uint64_t now_ms) const {
  return began_ms_ && now_ms > *began_ms_ ? now_ms - *began_ms_ : 0;
}

bool TriggerSearch::timeIsOver(uint64_t now_ms) const {
  constexpr uint64_t kMsPerSecond = 1000;
  const bool no_limit = timeout_s_ == 0 || timeout_s_ > std::numeric_limits<uint64_t>::max() / kMsPerSecond;
  if (fired_ || !began_ms_ || no_limit) return false;
  return now_ms - *began_ms_ >= timeout_s_ * kMsPerSecond;
}

TriggerSearch::Found TriggerSearch::scan(const host::WindowLease& window) {
  const bool sources_let_go_for_good = sources_used_ && sources_.empty();
  if (sources_let_go_for_good) return std::nullopt;
  const uint64_t first = window.info().first_sample_index;
  const uint64_t samples = window.info().num_samples;
  const std::span<const uint32_t> lines = engine_.lines();
  for (size_t i = 0; i < lines.size(); ++i) engine_lines_[i] = window.channel(lines[i]);
  if (!sources_.empty()) giveToSources(window);
  Found found = engine_.scan(engine_lines_, first, samples, takeFromSources());
  scanned_to_ = first + samples;
  return found;
}

TriggerSearch::Found TriggerSearch::hearSources() { return engine_.hear(takeFromSources()); }

void TriggerSearch::giveToSources(const host::WindowLease& window) {
  sources_used_ = true;
  for (size_t i = 0; i < sources_.size(); ++i) {
    const std::span<const uint32_t> places = sources_[i]->places();
    for (size_t l = 0; l < places.size(); ++l) source_lines_[i][l] = window.channel(places[l]);
    sources_[i]->give(source_lines_[i], window.info().first_sample_index, window.info().num_samples);
  }
}

std::span<const trigger_items::SourceNews> TriggerSearch::takeFromSources() {
  for (size_t i = 0; i < sources_.size(); ++i) {
    source_news_[i] = sources_[i]->take();
    if (!told_after_end_) told_after_end_ = source_news_[i].toldAfterEnd;
  }
  return source_news_;
}

std::expected<host::WindowLease, std::string> TriggerSearch::linesOf(const RunWindow& window) {
  if (!unpacked_lines_) {
    try {
      unpacked_lines_ = std::make_unique<host::WindowPool>(1, plan_.channels(), plan_.samplesPerWindow());
    } catch (const std::bad_alloc&) {
      return std::unexpected(std::format("no memory to look for trigger in window at sample {}", window.first_sample));
    }
  }
  std::optional<host::WindowLease> lease = unpacked_lines_->acquire();
  if (!lease) return std::unexpected("buffer for looking for trigger is still in use");
  const size_t bytes = (static_cast<size_t>(window.num_samples) + 7) / 8;
  for (const uint32_t line : lines_read_) {
    const RunChannel& channel = window.channels[line];
    const std::span<uint8_t> raw = lease->channel(line).first(bytes);
    if (channel.codec == SegmentCodec::Runs) {
      if (auto decoded = decodeRunSegment(channel.bytes, raw); !decoded) return std::unexpected(decoded.error());
    } else if (channel.bytes.size() == bytes) {
      std::copy(channel.bytes.begin(), channel.bytes.end(), raw.begin());
    } else {
      return std::unexpected(std::format("channel {} of window at sample {} holds {} bytes, not {}", line, window.first_sample,
                                         channel.bytes.size(), bytes));
    }
  }
  host::WindowInfo& info = lease->info();
  info.first_sample_index = window.first_sample;
  info.sample_rate_milli_hz = plan_.sampleRateMilliHz();
  info.num_channels = plan_.channels();
  info.num_samples = window.num_samples;
  return std::move(*lease);
}

void TriggerSearch::fire() {
  fired_ = true;
  letSourcesGo();
}

void TriggerSearch::letSourcesGo() {
  const bool next_attempt_may_use_them = !sources_used_;
  if (!next_attempt_may_use_them) {
    for (const auto& source : sources_) source->letGo();
  }
  sources_.clear();
  source_news_.clear();
}

void TriggerSearch::askForLastWord(uint64_t now_ms) {
  if (last_word_due_ms_) return;
  last_word_due_ms_ = now_ms + kTriggerLagMs;
  sources_ended_at_ = scanned_to_;
  for (const auto& source : sources_) source->end();
}

bool TriggerSearch::awaitsAnswerUpTo(uint64_t sample, uint64_t now_ms) {
  if (fired_ || unanswered_ || engine_.knownTo() >= sample) return false;
  if (!last_word_due_ms_ || now_ms < *last_word_due_ms_) return true;
  unanswered_ = std::format("decoder '{}' had not answered within {} ms", engine_.slowestDecoder(), kTriggerLagMs);
  return false;
}

bool TriggerSearch::awaitsEndOfSources(uint64_t now_ms) const {
  if (fired_ || !sources_used_ || sources_.empty() || unanswered_) return false;
  if (!last_word_due_ms_) return true;
  const auto over = [this](const trigger_items::SourceNews& news) { return news.knownTo > sources_ended_at_; };
  return now_ms < *last_word_due_ms_ && !std::ranges::all_of(source_news_, over);
}

}
