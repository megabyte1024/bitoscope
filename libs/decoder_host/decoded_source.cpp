/*
 * SPDX-License-Identifier: MIT
 */

#include "decoded_source.h"

#include <algorithm>
#include <exception>
#include <functional>
#include <utility>

#include "triggered_window.h"
#include "wait_guard.h"

namespace bitoscope::decoder_host {

std::expected<trigger_items::SourceNeeds, std::string> leastSourceNeeds(const TriggerLinesPlan& plan) {
  const auto bytes = triggerLinesBytes(plan);
  if (!bytes) return std::unexpected(bytes.error());
  return trigger_items::SourceNeeds{capture::triggerLagSamples(plan.sample_rate_milli_hz, plan.samples_per_window),
                                    *bytes + leastRingBytes(plan)};
}

struct DecodedSource::Work {
  explicit Work(StackRequest request)
      : before_thread_start_for_test(request.before_thread_start_for_test), job(std::move(request)) {}

  const std::function<void()> before_thread_start_for_test;

  StackJob job;
  size_t sources = 0;
  bool let_go = false;
  bool over = false;
  std::optional<SourceWorker::Clock::time_point> program_ends_at;
  bool program_ended = false;
  std::thread thread;
};

DecodedSource::DecodedSource(SourceWorker& worker, Work& work, size_t decoder)
    : worker_(worker), work_(&work), decoder_(decoder), places_(work.job.places(decoder)) {}

DecodedSource::~DecodedSource() { letGo(); }

std::expected<bool, std::string> DecodedSource::waitFor(std::chrono::milliseconds atMost, StackJob::Reached what) {
  if (work_ == nullptr) return std::unexpected("decoder of trigger was let go");
  StackJob& job = work_->job;
  if (auto reached = job.wait(atMost, what); !reached || !*reached) return reached;
  needs_ = {job.historySamples(decoder_), job.memoryBytes(decoder_)};
  started_ = started_ || what == StackJob::Reached::Started;
  return true;
}

std::expected<bool, std::string> DecodedSource::waitChecked(std::chrono::milliseconds atMost) {
  wait_guard::mayWait("DecodedSource::waitChecked");
  return waitFor(atMost, StackJob::Reached::Checked);
}

void DecodedSource::start() {
  if (work_ != nullptr) work_->job.start();
}

std::expected<bool, std::string> DecodedSource::waitStarted(std::chrono::milliseconds atMost) {
  wait_guard::mayWait("DecodedSource::waitStarted");
  return waitFor(atMost, StackJob::Reached::Started);
}

void DecodedSource::give(std::span<const std::span<const uint8_t>> lines, uint64_t firstSample, uint64_t samples) {
  if (work_ == nullptr || failure_) return;
  if (!started_) {
    failure_ = work_->job.notStartedText(decoder_);
    return;
  }
  if (auto given = work_->job.give(decoder_, lines, firstSample, samples, given_); !given) {
    failure_ = std::move(given.error());
    return;
  }
  given_ += samples;
}

trigger_items::SourceNews DecodedSource::take() {
  trigger_items::SourceNews news;
  if (work_ != nullptr) {
    StackJob& job = work_->job;
    const StackJob::Given given = started_ ? job.given(decoder_) : StackJob::Given{};
    const uint64_t first = given.first_sample;
    if (auto taken = job.tryTake(decoder_)) {
      if (!failure_) failure_ = std::move(taken->failure);
      news.items = std::move(taken->items);
      if (taken->told != told_) given_at_mark_ = given.samples;
      told_ = taken->told;
      later_begin_ = first + taken->later_items_begin_at;
      told_after_end_ = std::move(taken->told_after_end);
    }
    for (trigger_items::DecodedItem& item : news.items) {
      item.begin += first;
      item.end += first;
    }
    if (given.samples != 0) known_to_ = first + told_ + 1;
    if (!failure_ && known_to_ + needs_.historySamples + job.samplesPerWindow() < first + given.samples) {
      failure_ = job.behindText(decoder_, given.samples - given_at_mark_);
    }
  }
  news.knownTo = known_to_;
  news.laterItemsBeginAt = later_begin_;
  news.failure = failure_;
  news.toldAfterEnd = told_after_end_;
  return news;
}

void DecodedSource::end() {
  if (work_ != nullptr && started_) work_->job.endLines(decoder_);
}

void DecodedSource::letGo() {
  if (Work* const work = std::exchange(work_, nullptr)) {
    work->job.stopListening(decoder_);
    worker_.letGo(*work);
  }
}

SourceWorker::SourceWorker() {
  thread_ = std::thread([this] { serve(); });
}

SourceWorker::~SourceWorker() {
  wait_guard::mayWait("SourceWorker::~SourceWorker");
  {
    const std::lock_guard lock(mutex_);
    ending_ = true;
    changed_ = true;
  }
  wake_.notify_one();
  thread_.join();
}

std::vector<std::unique_ptr<DecodedSource>> SourceWorker::askStack(StackRequest request) {
  if (request.decoders.empty()) return {};
  auto work = std::make_unique<DecodedSource::Work>(std::move(request));
  std::vector<std::unique_ptr<DecodedSource>> sources;
  DecodedSource::Work& asked = *work;
  const std::vector<size_t> tops = asked.job.tops();
  asked.sources = tops.size();
  for (const size_t top : tops) {
    sources.push_back(std::unique_ptr<DecodedSource>(new DecodedSource(*this, asked, top)));
  }
  const std::lock_guard lock(mutex_);
  works_.push_back(std::move(work));
  try {
    if (asked.before_thread_start_for_test) asked.before_thread_start_for_test();
    asked.thread = std::thread([this, &asked] {
      asked.job.run();
      {
        const std::lock_guard over(mutex_);
        asked.over = true;
        changed_ = true;
      }
      wake_.notify_one();
    });
  } catch (const std::exception& e) {
    asked.over = true;
    asked.job.couldNotStart(e);
  }
  return sources;
}

void SourceWorker::letGo(DecodedSource::Work& work) {
  {
    const std::lock_guard lock(mutex_);
    if (--work.sources != 0) return;
    work.let_go = true;
    changed_ = true;
  }
  wake_.notify_one();
}

size_t SourceWorker::leaving() const {
  const std::lock_guard lock(mutex_);
  return static_cast<size_t>(std::ranges::count_if(works_, [](const auto& work) { return work->let_go; }));
}

uint64_t SourceWorker::leavingBytes() const {
  const std::lock_guard lock(mutex_);
  uint64_t bytes = 0;
  for (const auto& work : works_) {
    if (work->let_go) bytes += work->job.bytesTaken();
  }
  return bytes;
}

SourceWorker::Works::iterator SourceWorker::freeWork(Works::iterator at, std::unique_lock<std::mutex>& lock) {
  lock.unlock();
  if ((*at)->thread.joinable()) (*at)->thread.join();
  (*at)->job.freeLines();
  lock.lock();
  std::unique_ptr<DecodedSource::Work> gone = std::move(*at);
  at = works_.erase(at);
  lock.unlock();
  gone.reset();
  lock.lock();
  return at;
}

void SourceWorker::serve() {
  std::unique_lock lock(mutex_);
  for (;;) {
    changed_ = false;
    std::optional<Clock::time_point> next;
    for (auto at = works_.begin(); at != works_.end();) {
      DecodedSource::Work& work = **at;
      if (work.let_go && work.over) {
        at = freeWork(at, lock);
        continue;
      }
      if (work.let_go && !work.program_ends_at) {
        work.program_ends_at = Clock::now() + kSourceCancelLimit;
        lock.unlock();
        work.job.cancel();
        lock.lock();
      }
      if (work.program_ends_at && !work.program_ended) {
        if (Clock::now() < *work.program_ends_at) {
          next = next ? (std::min)(*next, *work.program_ends_at) : *work.program_ends_at;
        } else {
          work.program_ended = true;
          lock.unlock();
          work.job.endPrograms();
          lock.lock();
        }
      }
      ++at;
    }
    if (ending_ && works_.empty()) return;
    const auto changed = [this] { return changed_; };
    if (next) {
      wake_.wait_until(lock, *next, changed);
    } else {
      wake_.wait(lock, changed);
    }
  }
}

}
