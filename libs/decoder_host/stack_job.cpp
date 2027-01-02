/*
 * SPDX-License-Identifier: MIT
 */

#include "stack_job.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <format>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <ranges>
#include <thread>
#include <utility>

#include "capture_plan.h"
#include "lent_program.h"
#include "memory_exhausted.h"
#include "running_items.h"
#include "thrown_text.h"
#include "told_items.h"
#include "told_promise.h"
#include "triggered_window.h"

namespace bitoscope::decoder_host {

namespace dec = ipc::decoder;
using capture::plan_detail::formatDuration;
using capture::plan_detail::withThousands;

namespace {

constexpr uint64_t kSilentWhileWaitingMs = 2 * bulk_ring::kMaxWakeWaitMs;
constexpr std::chrono::milliseconds kHeldBackLately{100};

uint64_t ringBytes(const DecodeJobOptions& job, uint32_t lines) {
  return bulk_ring::layout::slotOffset(job.slot_bytes_per_channel * lines, job.slot_count);
}

dec::DecoderInfo infoOf(const StackedDecoder& decoder) {
  if (const dec::DecoderInfo* known = decoder.programs->decoder(decoder.setup.decoder)) return *known;
  dec::DecoderInfo unknown;
  unknown.name = decoder.setup.decoder;
  return unknown;
}

}

uint64_t leastRingBytes(const TriggerLinesPlan& plan) {
  return ringBytes(sizedFor(triggerJobOptions(plan), 0).job, plan.lines);
}

struct StackJob::Stage {
  Stage(const StackRequest& request, size_t at)
      : asked(request.decoders[at]),
        plan(linesOf(request, at)),
        info(infoOf(asked)),
        setup(asked.setup),
        items(info, asked.rows) {
    setup.facts = request.decoders.back().setup.facts;
    setup.facts.totalSamples = kEndlessSamples;
    setup.facts.totalIsBound = true;
  }

  bool readsLines() const { return plan.lines != 0; }

  const StackedDecoder& asked;
  const TriggerLinesPlan plan;
  const dec::DecoderInfo info;
  dec::JobSetup setup;
  std::vector<size_t> needs;
  std::vector<size_t> read_lines;
  size_t line_count = 0;
  std::map<std::string, std::shared_ptr<RunningItems>> inputs;
  RunningOutputs outputs;

  DecodeJobOptions options;
  uint64_t late = 0;
  uint64_t late_through = 0;
  uint64_t memory_bytes = 0;

  std::atomic<uint64_t> told{0};
  std::atomic<bool> listened_to{true};
  bool started = false;
  std::optional<TriggerLines> lines;
  ToldItems items;
  std::optional<std::string> told_after_end;
};

StackJob::StackJob(StackRequest request) : request_(std::move(request)), problem_(problemOf(request_)) {
  for (size_t at = 0; at < request_.decoders.size(); ++at) {
    Stage& stage = *stages_.emplace_back(std::make_unique<Stage>(request_, at));
    for (const StackLink& link : stage.asked.reads) {
      if (link.from < at) std::ranges::copy(stageAt(link.from).needs, std::back_inserter(stage.needs));
    }
    stage.needs.push_back(at);
    std::ranges::sort(stage.needs);
    const auto twice = std::ranges::unique(stage.needs);
    stage.needs.erase(twice.begin(), twice.end());
    std::ranges::copy_if(stage.needs, std::back_inserter(stage.read_lines),
                         [this](size_t needed) { return stageAt(needed).readsLines(); });
    for (const size_t reader : stage.read_lines) stage.line_count += stageAt(reader).plan.lines;
    if (problem_) continue;
    stage.setup.inputs = inputsOf(request_, at);
    for (const StackLink& link : stage.asked.reads) {
      auto queue = std::make_shared<RunningItems>();
      stage.inputs[link.input] = queue;
      stageAt(link.from).outputs.add(link.output, std::move(queue));
    }
  }
  for (const auto& stage : stages_) stage->setup.outputs = stage->outputs.names();
  unchecked_ = not_started_ = stages_.size();
}

StackJob::~StackJob() = default;

StackJob::Stage& StackJob::stageAt(size_t decoder) { return *stages_[decoder]; }

const StackJob::Stage& StackJob::stageAt(size_t decoder) const { return *stages_[decoder]; }

std::vector<size_t> StackJob::tops() const {
  std::vector<size_t> tops;
  for (size_t at = 0; at < stages_.size(); ++at) {
    if (!stageAt(at).asked.rows.empty() || at + 1 == stages_.size()) tops.push_back(at);
  }
  return tops;
}

std::vector<uint32_t> StackJob::places(size_t top) const {
  std::vector<uint32_t> places;
  for (const size_t reader : stageAt(top).read_lines) {
    for (const dec::ChannelBinding& line : stageAt(reader).asked.setup.channels) places.push_back(line.channel);
  }
  return places;
}

uint64_t StackJob::lagSamples() const {
  return capture::triggerLagSamples(stages_.back()->plan.sample_rate_milli_hz, request_.samples_per_window);
}

std::string StackJob::notStartedText(size_t top) const {
  const Stage& stage = stageAt(top);
  return saidBy(stage.asked, std::format("decoder '{}' was given lines before it was started", stage.info.name));
}

void StackJob::run() {
  if (problem_) return fail(stageAt(problem_->decoder), problem_->message);
  std::vector<std::jthread> others;
  for (const auto& stage : stages_ | std::views::drop(1)) {
    try {
      if (request_.before_thread_start_for_test) request_.before_thread_start_for_test();
      others.emplace_back([this, &stage] { runStage(*stage); });
    } catch (const std::exception& e) {
      return threadRefused(*stage, e);
    }
  }
  runStage(*stages_.front());
}

void StackJob::runStage(Stage& stage) {
  Done done;
  try {
    done = job(stage);
  } catch (const std::exception& e) {
    done = std::unexpected(host::textOrOutOfMemory([&] { return thrownText(e); }));
  }
  if (!done) fail(stage, std::move(done.error()));
}

void StackJob::threadRefused(const Stage& stage, const std::exception& why) {
  fail(stage, host::textOrOutOfMemory([&] { return std::format("could not be started: {}", thrownText(why)); }));
}

void StackJob::fail(const Stage& stage, std::string text) {
  {
    const std::lock_guard lock(mutex_);
    if (!failure_) failure_ = host::textOrOutOfMemory([&] { return saidBy(stage.asked, std::move(text)); });
  }
  changed_.notify_all();
  cancel_.request_stop();
}

StackJob::Done StackJob::job(Stage& stage) {
  auto lease = stage.asked.programs->take(end_programs_.get_token());
  if (!lease) return std::unexpected(noProcessMessage(stage.info.name, lease.error()));
  DecoderPluginClient& client = lease->client();
  LentProgram program(client, std::move(*lease), end_programs_.get_token());
  if (const Done accepted = check(stage, program); !accepted) return accepted;
  std::optional<StackProblem> too_late;
  {
    std::unique_lock lock(mutex_);
    if (--unchecked_ == 0) {
      too_late = addUpLateness();
      checked_ = !too_late;
      changed_.notify_all();
    }
    if (!too_late && !changed_.wait(lock, cancel_.get_token(), [this] { return checked_ && may_start_; })) return {};
  }
  if (too_late) {
    fail(stageAt(too_late->decoder), std::move(too_late->message));
    return {};
  }
  return decode(stage, program);
}

StackJob::Done StackJob::check(Stage& stage, LentProgram& program) {
  const auto answer = program.client().checkJob(stage.setup);
  if (!answer) {
    if (answer.error().kind == JobFailure::NoAnswer) program.didNotAnswer();
    return std::unexpected(answer.error().message);
  }
  const auto late = toldLateBy(stage.info, stage.asked.rows, *answer);
  if (!late) return std::unexpected(late.error());
  const uint64_t look_ahead = stage.readsLines() ? answer->lookAheadSamples : 0;
  const SizedJob sized = sizedFor(triggerJobOptions(stage.plan), look_ahead);
  const uint64_t most_ahead = sized.warning ? (std::min)(lagSamples(), sized.warning->floor_samples) : lagSamples();
  if (look_ahead > most_ahead) {
    return std::unexpected(std::format(
        "decoder '{}' looks {} ahead, but trigger waits for decoder at most {}: trigger without it", stage.info.name,
        formatDuration(look_ahead, stage.plan.sample_rate_milli_hz),
        formatDuration(most_ahead, stage.plan.sample_rate_milli_hz)));
  }
  const std::lock_guard lock(mutex_);
  stage.options = sized.job;
  stage.late = *late;
  stage.memory_bytes = stage.inputs.size() * kItemQueueBytes + stage.options.most_waiting_bytes;
  if (stage.readsLines()) {
    stage.memory_bytes += *triggerLinesBytes(stage.plan) + ringBytes(stage.options, stage.plan.lines);
  }
  return {};
}

std::optional<StackProblem> StackJob::addUpLateness() {
  const uint64_t waits = lagSamples() + request_.samples_per_window;
  const uint64_t most_late = waits < kEndlessSamples ? kEndlessSamples - waits : 0;
  for (size_t at = 0; at < stages_.size(); ++at) {
    Stage& stage = stageAt(at);
    uint64_t below = 0;
    for (const StackLink& link : stage.asked.reads) below = (std::max)(below, stageAt(link.from).late_through);
    stage.late_through = lateThrough(below, stage.late);
    if (stage.late_through <= most_late) continue;
    if (stage.late == UINT64_MAX) {
      return StackProblem{at, std::format("decoder '{}' tells its results any time after they have ended with these settings: "
                                          "no trigger can wait for that",
                                          stage.info.name)};
    }
    return StackProblem{
        at, std::format("decoder '{}' says its results come up to {} samples late: no trigger can wait for that",
                        stage.info.name, withThousands(stage.late_through))};
  }
  return std::nullopt;
}

uint64_t StackJob::mostGiven(const Stage& stage) const {
  uint64_t most = 0;
  for (const size_t reader : stage.read_lines) {
    if (const auto& lines = stageAt(reader).lines) most = (std::max)(most, lines->givenSamples());
  }
  return most;
}

template <class Tell>
bool StackJob::hear(Stage& stage, const Tell& tell) {
  Done heard;
  {
    const std::lock_guard lock(mutex_);
    if (failure_) return false;
    if (request_.while_taking_in_for_test) request_.while_taking_in_for_test();
    heard = tell(mostGiven(stage));
    if (!heard) failure_ = saidBy(stage.asked, std::move(heard.error()));
  }
  if (heard) return true;
  changed_.notify_all();
  cancel_.request_stop();
  return false;
}

void StackJob::accepted(Stage& stage) {
  {
    const std::lock_guard lock(mutex_);
    if (std::exchange(stage.started, true)) return;
    --not_started_;
  }
  changed_.notify_all();
}

StackJob::Done StackJob::decode(Stage& stage, LentProgram& program) {
  if (stage.readsLines()) {
    auto made = TriggerLines::create(stage.plan);
    if (!made) return std::unexpected(made.error());
    const std::lock_guard lock(mutex_);
    stage.lines.emplace(std::move(*made));
    bytes_taken_.fetch_add(stage.memory_bytes);
  }
  DecodeJobOptions options = stage.options;
  options.timing = request_.timing;
  options.cancel = cancel_.get_token();
  options.told_rows = stage.asked.rows;
  options.hold_items_while = stage.outputs.full();
  options.before_item_feed = [this, &stage](std::string_view) { accepted(stage); };
  options.on_byte_values = [](std::span<const std::vector<uint8_t>>) {};
  options.on_told = [this, &stage, onward = stage.outputs.told()](uint64_t mark) {
    const auto told = [&](uint64_t given) {
      const uint64_t last_sample_stays_open = mark == given ? mark - 1 : mark;
      return stage.items.told(last_sample_stays_open, given);
    };
    if (!hear(stage, told)) return;
    stage.told.store(mark);
    onward(mark);
  };
  const auto on_settled = [this, &stage](uint64_t mark) {
    (void)hear(stage, [&](uint64_t given) { return stage.items.settled(mark, given); });
  };
  const auto on_annotations = [this, &stage](std::span<const dec::Annotation> batch) {
    if (!stage.listened_to.load()) return;
    (void)hear(stage, [&](uint64_t given) { return stage.items.add(batch, given); });
  };
  const auto on_items = [this, &stage, onward = stage.outputs.items()](std::string_view output,
                                                                       std::span<const dec::StreamItem> batch) {
    if (hear(stage, [&](uint64_t given) { return stage.items.checkPut(output, batch, given); })) onward(output, batch);
  };
  FeedFunction feed;
  if (stage.readsLines()) {
    feed = [this, &stage, from_lines = stage.lines->feed(stage.outputs.full())](host::DecodeRingProducer& ring,
                                                                               const StopFlag& stop) {
      accepted(stage);
      return from_lines(ring, stop);
    };
  }
  ItemInputs in;
  for (const auto& [name, queue] : stage.inputs) in[name] = queue.get();
  DecoderPluginClient& client = program.client();
  const auto done =
      !stage.readsLines()    ? client.decodeItems(stage.setup, in, options, on_annotations, on_items, on_settled)
      : stage.inputs.empty() ? client.decode(stage.setup, feed, options, on_annotations, on_items, on_settled)
                             : client.decodeMixed(stage.setup, feed, in, options, on_annotations, on_items, on_settled);
  if (!done) {
    if (done.error().kind == JobFailure::NoAnswer) program.didNotAnswer();
    return std::unexpected(done.error().message);
  }
  (void)hear(stage, [&](uint64_t given) {
    stage.told_after_end = done->told_after_end;
    return stage.items.told(given, given);
  });
  stage.outputs.end();
  return {};
}

void StackJob::start() {
  {
    const std::lock_guard lock(mutex_);
    may_start_ = true;
  }
  changed_.notify_all();
}

std::expected<bool, std::string> StackJob::wait(std::chrono::milliseconds at_most, Reached what) {
  std::unique_lock lock(mutex_);
  const auto reached = [&] { return what == Reached::Checked ? checked_ : not_started_ == 0; };
  changed_.wait_for(lock, at_most, [&] { return reached() || failure_; });
  if (failure_) return std::unexpected(*failure_);
  return reached();
}

uint64_t StackJob::historySamples(size_t top) const { return lagSamples() + stageAt(top).late_through; }

uint64_t StackJob::memoryBytes(size_t top) const {
  std::vector<size_t> counted;
  for (const size_t earlier : tops()) {
    if (earlier < top) std::ranges::copy(stageAt(earlier).needs, std::back_inserter(counted));
  }
  uint64_t bytes = 0;
  for (const size_t needed : stageAt(top).needs) {
    if (!std::ranges::contains(counted, needed)) bytes += stageAt(needed).memory_bytes;
  }
  return bytes;
}

StackJob::Done StackJob::give(size_t top, std::span<const std::span<const uint8_t>> lines, uint64_t first_sample,
                              uint64_t samples, uint64_t given_before) {
  const bool as_asked = lines.size() == stageAt(top).line_count;
  size_t from = 0;
  for (const size_t reader : stageAt(top).read_lines) {
    Stage& stage = stageAt(reader);
    TriggerLines& queue = *stage.lines;
    const auto refuse = [&](LinesRefusal refusal) -> Done {
      if (refusal == LinesRefusal::Behind) return std::unexpected(behindText(top, 0));
      return std::unexpected(saidBy(stage.asked, queue.refusalText(refusal)));
    };
    if (!as_asked) return refuse(LinesRefusal::WrongShape);
    const auto own = lines.subspan(from, stage.plan.lines);
    from += stage.plan.lines;
    if (queue.givenSamples() > given_before) {
      if (first_sample != queue.firstSample().value_or(0) + given_before) return refuse(LinesRefusal::NotNext);
      continue;
    }
    if (const auto given = queue.give(own, first_sample, samples); !given) return refuse(given.error());
  }
  return {};
}

void StackJob::endLines(size_t top) {
  for (const size_t reader : stageAt(top).read_lines) stageAt(reader).lines->end();
}

StackJob::Given StackJob::given(size_t top) const {
  Given least{0, UINT64_MAX};
  for (const size_t reader : stageAt(top).read_lines) {
    const TriggerLines& lines = *stageAt(reader).lines;
    least.first_sample = lines.firstSample().value_or(0);
    least.samples = (std::min)(least.samples, lines.givenSamples());
  }
  return least;
}

std::optional<StackJob::News> StackJob::tryTake(size_t top) {
  const std::unique_lock lock(mutex_, std::try_to_lock);
  if (!lock) return std::nullopt;
  Stage& stage = stageAt(top);
  News news{stage.items.take(), stage.items.toldTo(), stage.items.laterItemsBeginAt(), failure_, std::nullopt};
  for (const size_t needed : stage.needs) {
    if (!news.told_after_end) news.told_after_end = stageAt(needed).told_after_end;
  }
  return news;
}

void StackJob::stopListening(size_t top) { stageAt(top).listened_to.store(false); }

uint64_t StackJob::behindBy(const Stage& stage) const {
  uint64_t there = stage.readsLines() ? stage.lines->givenSamples() : UINT64_MAX;
  for (const StackLink& link : stage.asked.reads) there = (std::min)(there, stageAt(link.from).told.load());
  const uint64_t done = lateThrough(stage.told.load(), stage.late);
  return there > done ? there - done : 0;
}

const StackJob::Stage& StackJob::slowest(size_t top) const {
  const std::vector<size_t>& needs = stageAt(top).needs;
  const auto holds_others_back = [this](size_t at) {
    return std::ranges::any_of(stageAt(at).inputs, [](const auto& i) { return i.second->fullLately(kHeldBackLately); });
  };
  const auto holding = std::ranges::find_if(needs | std::views::reverse, holds_others_back);
  if (holding != std::ranges::rend(needs)) return stageAt(*holding);
  return stageAt(*std::ranges::max_element(needs, {}, [this](size_t at) { return behindBy(stageAt(at)); }));
}

std::string StackJob::behindText(size_t top, uint64_t given_since_mark) const {
  const Stage& stage = slowest(top);
  const auto has_taken_all = [](const auto& input) { return input.second->waiting() == 0; };
  const bool reads_all = stage.readsLines() && stage.lines->waitingSamples() <= stage.plan.samples_per_window &&
                         stage.lines->silentMs() < kSilentWhileWaitingMs &&
                         std::ranges::all_of(stage.inputs, has_taken_all);
  if (reads_all && given_since_mark >= lagSamples()) {
    return saidBy(stage.asked,
                  std::format("decoder '{}' does not tell how far it has read: trigger without it", stage.info.name));
  }
  const TriggerLines& lines = *stageAt(stageAt(top).read_lines.front()).lines;
  return saidBy(stage.asked,
                std::format("decoder '{}' is {}", stage.info.name, lines.refusalText(LinesRefusal::Behind)));
}

void StackJob::freeLines() {
  for (const auto& stage : stages_) stage->lines.reset();
}

}
