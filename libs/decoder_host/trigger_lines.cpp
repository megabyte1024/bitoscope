/*
 * SPDX-License-Identifier: MIT
 */

#include "trigger_lines.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <format>
#include <limits>
#include <new>
#include <thread>
#include <utility>
#include <vector>

#include "capture_plan.h"
#include "decoder.h"
#include "large_memory.h"
#include "ring_feed.h"
#include "triggered_window.h"
#include "wait_guard.h"

namespace bitoscope::decoder_host {

namespace {

constexpr uint64_t kEnded = uint64_t{1} << 63;
constexpr uint64_t kRefused = uint64_t{1} << 62;
constexpr uint64_t kGivenBytes = kRefused - 1;
constexpr uint64_t kQuietCellBytes = kQuietCellSamples / 8;
constexpr uint64_t kWrittenAtOnceBytes = uint64_t{128} * 1024;

uint64_t lagSamples(const TriggerLinesPlan& plan) {
  return capture::triggerLagSamples(plan.sample_rate_milli_hz, plan.samples_per_window);
}

uint64_t lagBytes(const TriggerLinesPlan& plan) { return lagSamples(plan) / 8 + (lagSamples(plan) % 8 != 0 ? 1 : 0); }

uint64_t bytesOfLine(const TriggerLinesPlan& plan) { return lagBytes(plan) + plan.samples_per_window / 8; }

static_assert(decode::kMaxChannels == 32 && capture::kTriggerLagMs == 500 && capture::kTriggerLagWindows == 4,
              "bytes of all lines, up to 32 * (rate / 2000 + window) / 8, must stay below 2^64");

std::string textOf(LinesRefusal refusal, const TriggerLinesPlan& plan) {
  switch (refusal) {
    case LinesRefusal::Behind:
      return std::format("{} behind: use lower sample rate or trigger without it",
                         capture::plan_detail::formatDuration(lagSamples(plan), plan.sample_rate_milli_hz));
    case LinesRefusal::NotNext:
      return "lines given to it do not follow those before them";
    case LinesRefusal::PartOfByte:
      return "lines given to it end inside byte";
    case LinesRefusal::WrongShape:
      break;
  }
  return "lines given to it are not those of window that was planned";
}

}

struct TriggerLines::Queue {
  struct Stretch {
    uint64_t bytes = 0;
    std::optional<uint32_t> quiet;
  };

  explicit Queue(const TriggerLinesPlan& planned, uint64_t bytes)
      : plan(planned),
        lag_bytes(lagBytes(planned)),
        line_bytes(bytesOfLine(planned)),
        store(std::make_unique<uint8_t[]>(static_cast<size_t>(bytes))) {
    for (uint32_t i = 0; i < plan.lines; ++i) {
      planes.emplace_back(store.get() + i * line_bytes, static_cast<size_t>(line_bytes));
    }
  }
  ~Queue() {
    const uint64_t bytes = plan.lines * line_bytes;
    free_worker::mayFree(bytes, "TriggerLines::Queue::~Queue");
    free_worker::givePagesBack(store.get(), static_cast<size_t>(bytes));
  }
  Queue(const Queue&) = delete;
  Queue& operator=(const Queue&) = delete;

  void copyIn(uint32_t line, uint64_t at, std::span<const uint8_t> bytes);
  std::optional<uint32_t> quietLevels(uint64_t from, uint64_t end) const;
  Stretch stretchFrom(uint64_t taken_to, uint64_t given_to) const;
  std::expected<void, FeedError> feed(host::DecodeRingProducer& ring, const StopFlag& stop,
                                      const std::function<bool()>& hold_while);

  const TriggerLinesPlan plan;
  const uint64_t lag_bytes;
  const uint64_t line_bytes;
  const std::unique_ptr<uint8_t[]> store;
  std::vector<std::span<const uint8_t>> planes;
  uint64_t first_sample = 0;
  LinesRefusal refusal = LinesRefusal::Behind;
  std::atomic<uint64_t> given{0};
  std::atomic<uint64_t> taken{0};
  std::atomic<uint64_t> silent_ms{0};
  std::atomic<bool> fed{false};
};

void TriggerLines::Queue::copyIn(uint32_t line, uint64_t at, std::span<const uint8_t> bytes) {
  uint8_t* const to = store.get() + line * line_bytes;
  const size_t head = static_cast<size_t>((std::min)(uint64_t{bytes.size()}, line_bytes - at));
  std::memcpy(to + at, bytes.data(), head);
  std::memcpy(to, bytes.data() + head, bytes.size() - head);
}

std::optional<uint32_t> TriggerLines::Queue::quietLevels(uint64_t from, uint64_t end) const {
  if (end - from < kQuietCellBytes) return std::nullopt;
  uint32_t levels = 0;
  for (uint32_t i = 0; i < plan.lines; ++i) {
    const uint8_t* const cell = planes[i].data() + from;
    if (cell[0] != 0x00 && cell[0] != 0xFF) return std::nullopt;
    if (std::memcmp(cell, cell + 1, static_cast<size_t>(kQuietCellBytes - 1)) != 0) return std::nullopt;
    if (cell[0] != 0x00) levels |= uint32_t{1} << i;
  }
  return levels;
}

TriggerLines::Queue::Stretch TriggerLines::Queue::stretchFrom(uint64_t taken_to, uint64_t given_to) const {
  const uint64_t from = taken_to % line_bytes;
  const uint64_t limit = (std::min)({from + (given_to - taken_to), line_bytes, from + kWrittenAtOnceBytes});
  const std::optional<uint32_t> quiet = quietLevels(from, limit);
  uint64_t end = (std::min)(from + kQuietCellBytes, limit);
  while (end < limit && quietLevels(end, limit) == quiet) end = (std::min)(end + kQuietCellBytes, limit);
  return {end - from, quiet};
}

std::expected<void, FeedError> TriggerLines::Queue::feed(host::DecodeRingProducer& ring, const StopFlag& stop,
                                                         const std::function<bool()>& hold_while) {
  if (fed.exchange(true)) {
    return std::unexpected(FeedError{FeedFailure::Failed, "lines for trigger go to one job only"});
  }
  const auto silentFor = [&ring] {
    const uint64_t beat = ring.ring().consumerHeartbeatMs();
    const uint64_t now = ring.ring().nowMs();
    return now > beat ? now - beat : 0;
  };
  for (;;) {
    if (stop.load(std::memory_order_relaxed)) return std::unexpected(FeedError{FeedFailure::Stopped, "stopped"});
    const uint64_t state = given.load(std::memory_order_acquire);
    if ((state & kRefused) != 0) return std::unexpected(FeedError{FeedFailure::Failed, textOf(refusal, plan)});
    silent_ms.store(silentFor(), std::memory_order_relaxed);
    const uint64_t given_to = state & kGivenBytes;
    const uint64_t taken_to = ring.nextSample() / 8;
    if (taken_to == given_to || (hold_while && hold_while())) {
      if (taken_to == given_to && (state & kEnded) != 0) return {};
      ring.flush();
      std::this_thread::sleep_for(kLinesWait);
      continue;
    }
    const Stretch next = stretchFrom(taken_to, given_to);
    const uint64_t deadline = ring.ring().nowMs() + static_cast<uint64_t>(kLinesWait.count());
    std::expected<void, host::DecodeRingError> written;
    if (next.quiet) {
      std::array<uint8_t, sizeof(uint32_t)> levels{};
      for (size_t i = 0; i < levels.size(); ++i) levels[i] = static_cast<uint8_t>(*next.quiet >> (8 * i));
      written = ring.writeSkip(levels, next.bytes * 8, deadline);
    } else {
      written = ring.writePlanes(planes, taken_to % line_bytes * 8, next.bytes * 8, deadline);
    }
    taken.store(ring.nextSample() / 8, std::memory_order_release);
    if (!written && written.error().kind != host::DecodeRingErrorKind::Timeout) {
      return std::unexpected(feedErrorOf(written.error()));
    }
  }
}

std::expected<uint64_t, std::string> triggerLinesBytes(const TriggerLinesPlan& plan) {
  if (plan.lines == 0 || plan.lines > decode::kMaxChannels) {
    return std::unexpected(
        std::format("decoder for trigger reads 1 to {} lines, not {}", decode::kMaxChannels, plan.lines));
  }
  if (plan.sample_rate_milli_hz == 0) return std::unexpected("lines for trigger need sample rate");
  if (plan.samples_per_window == 0 || plan.samples_per_window % 8 != 0) {
    return std::unexpected(
        std::format("lines for trigger need windows of whole bytes, not of {} samples", plan.samples_per_window));
  }
  return plan.lines * bytesOfLine(plan);
}

DecodeJobOptions triggerJobOptions(const TriggerLinesPlan& plan) {
  constexpr uint64_t kMilliHzPerSampleInMs = 1'000'000;
  DecodeJobOptions options = withSlotsOfWindows({}, plan.samples_per_window);
  options.progress_step = (std::max)(uint64_t{1}, plan.sample_rate_milli_hz / kMilliHzPerSampleInMs);
  return options;
}

std::expected<TriggerLines, std::string> TriggerLines::create(const TriggerLinesPlan& plan) {
  wait_guard::mayWait("TriggerLines::create");
  const auto bytes = triggerLinesBytes(plan);
  if (!bytes) return std::unexpected(bytes.error());
  const auto noMemory = [&] {
    return std::unexpected(
        std::format("no memory for lines that wait for decoder ({})", capture::plan_detail::formatSize(*bytes)));
  };
  if (*bytes > std::numeric_limits<size_t>::max()) return noMemory();
  try {
    return TriggerLines(std::make_shared<Queue>(plan, *bytes));
  } catch (const std::bad_alloc&) {
    return noMemory();
  }
}

TriggerLines::TriggerLines(std::shared_ptr<Queue> queue) : queue_(std::move(queue)) {}

TriggerLines::~TriggerLines() {
  if (queue_) end();
}

std::expected<void, LinesRefusal> TriggerLines::give(std::span<const std::span<const uint8_t>> lines,
                                                     uint64_t first_sample, uint64_t samples) {
  Queue& queue = *queue_;
  const uint64_t state = queue.given.load(std::memory_order_relaxed);
  if ((state & kRefused) != 0) return std::unexpected(queue.refusal);
  if ((state & kEnded) != 0) return {};
  const auto refuse = [&](LinesRefusal refusal) {
    queue.refusal = refusal;
    queue.given.store(state | kRefused, std::memory_order_release);
    return std::unexpected(refusal);
  };
  if (samples % 8 != 0) return refuse(LinesRefusal::PartOfByte);
  const uint64_t bytes = samples / 8;
  const auto tooShort = [bytes](std::span<const uint8_t> line) { return line.size() < bytes; };
  if (lines.size() != queue.plan.lines || samples > queue.plan.samples_per_window ||
      std::ranges::any_of(lines, tooShort)) {
    return refuse(LinesRefusal::WrongShape);
  }
  if (state == 0) queue.first_sample = first_sample;
  if (first_sample != queue.first_sample + state * 8) return refuse(LinesRefusal::NotNext);
  if (state - queue.taken.load(std::memory_order_acquire) > queue.lag_bytes) return refuse(LinesRefusal::Behind);
  for (uint32_t i = 0; i < queue.plan.lines; ++i) {
    queue.copyIn(i, state % queue.line_bytes, lines[i].first(static_cast<size_t>(bytes)));
  }
  queue.given.store(state + bytes, std::memory_order_release);
  return {};
}

void TriggerLines::end() {
  queue_->given.store(queue_->given.load(std::memory_order_relaxed) | kEnded, std::memory_order_release);
}

FeedFunction TriggerLines::feed(std::function<bool()> hold_while) const {
  return [queue = queue_, hold_while = std::move(hold_while)](host::DecodeRingProducer& ring, const StopFlag& stop) {
    return queue->feed(ring, stop, hold_while);
  };
}

std::optional<uint64_t> TriggerLines::firstSample() const {
  if ((queue_->given.load(std::memory_order_acquire) & kGivenBytes) == 0) return std::nullopt;
  return queue_->first_sample;
}

uint64_t TriggerLines::givenSamples() const {
  return (queue_->given.load(std::memory_order_acquire) & kGivenBytes) * 8;
}

uint64_t TriggerLines::silentMs() const { return queue_->silent_ms.load(std::memory_order_relaxed); }

uint64_t TriggerLines::waitingSamples() const {
  const uint64_t given = queue_->given.load(std::memory_order_acquire) & kGivenBytes;
  const uint64_t taken = queue_->taken.load(std::memory_order_acquire);
  return taken < given ? (given - taken) * 8 : 0;
}

std::string TriggerLines::refusalText(LinesRefusal refusal) const { return textOf(refusal, queue_->plan); }

}
