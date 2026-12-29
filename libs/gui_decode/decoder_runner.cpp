/*
 * SPDX-License-Identifier: MIT
 */

#include "decoder_runner.h"

#include "wait_guard.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <format>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>

#include "chain_stepper.h"
#include "decode_budget.h"
#include "decoded_annotations.h"
#include "free_worker.h"
#include "gui_event_handlers.h"
#include "job_memory.h"
#include "live_run_capture.h"

namespace bitoscope::gui_decode {

namespace {

namespace decode = bitoscope::decode;
using Result = std::expected<std::shared_ptr<const DecodedAnnotations>, std::string>;

struct RunShared {
  std::uint64_t run;
  gui_events::GuiEventQueue& queue;
  std::uint64_t budgetBytes;
  std::shared_ptr<LockedMemory> memory;
  ProgressClock clock;
  std::stop_token cancel;
  std::mutex progressMutex{};
};

void post(gui_events::GuiEventQueue& queue, std::uint64_t run, std::size_t index, Result result) {
  auto shared = std::make_shared<const Result>(std::move(result));
  queue.post([run, index, shared](const gui_events::GuiEventHandlers& handlers) {
    if (handlers.onDecoderResult) handlers.onDecoderResult(run, index, *shared);
  });
}

void postChecked(gui_events::GuiEventQueue& queue, std::uint64_t run, std::size_t index,
                 std::optional<std::string> refusal) {
  queue.post([run, index, refusal = std::move(refusal)](const gui_events::GuiEventHandlers& handlers) {
    if (handlers.onDecoderChecked) handlers.onDecoderChecked(run, index, refusal);
  });
}

void postOverBudget(gui_events::GuiEventQueue& queue, std::uint64_t run, std::size_t index) {
  queue.post([run, index](const gui_events::GuiEventHandlers& handlers) {
    if (handlers.onDecoderOverBudget) handlers.onDecoderOverBudget(run, index);
  });
}

void postProgress(gui_events::GuiEventQueue& queue, std::uint64_t run, std::size_t index,
                  std::shared_ptr<const DecodeProgress> progress) {
  queue.post([run, index, progress = std::move(progress)](const gui_events::GuiEventHandlers& handlers) {
    if (handlers.onDecoderProgress) handlers.onDecoderProgress(run, index, *progress);
  });
}

struct SnapshotCharge {
  explicit SnapshotCharge(std::shared_ptr<LockedMemory> locked)
      : memory(std::move(locked)), share(*memory, MemoryShare::Kind::Snapshot) {}
  std::shared_ptr<LockedMemory> memory;
  MemoryShare share;
};

struct HeldSnapshot {
  HeldSnapshot(annotation_groups::AnnotationGroups groups, std::shared_ptr<SnapshotCharge> owner)
      : bytes(groups.memoryBytes()), annotations(std::move(groups)), charge(std::move(owner)) {}
  ~HeldSnapshot() { charge->share.release(bytes); }
  HeldSnapshot(const HeldSnapshot&) = delete;
  HeldSnapshot& operator=(const HeldSnapshot&) = delete;
  std::uint64_t memoryBytes() const { return bytes; }
  std::size_t bytes;
  DecodedAnnotations annotations;
  std::shared_ptr<SnapshotCharge> charge;
};

class RoutedMemory final : public annotation_groups::AnnotationMemory {
 public:
  explicit RoutedMemory(annotation_groups::AnnotationMemory& to) : to_(&to) {}
  void routeTo(annotation_groups::AnnotationMemory& to) { to_ = &to; }
  bool acquire(std::size_t bytes) override { return to_->acquire(bytes); }
  void release(std::size_t bytes) override { to_->release(bytes); }

 private:
  annotation_groups::AnnotationMemory* to_;
};

class GroupingSink final : public decode::AnnotationSink {
 public:
  GroupingSink(RunShared& shared, std::size_t index, std::uint64_t captureSamples, decode::JobMemory& job)
      : shared_(shared), index_(index), captureSamples_(captureSamples), job_(job), share_(*shared.memory),
        route_(share_), builder_(route_) {}
  ~GroupingSink() override { giveBackSnapshot(); }
  GroupingSink(const GroupingSink&) = delete;
  GroupingSink& operator=(const GroupingSink&) = delete;

  void add(std::span<const decode::Annotation> batch) override {
    if (!builder_.add(batch)) job_.useUp();
  }
  bool takesBytes() const override { return true; }
  void addBytes(const decode::Annotation& annotation, std::span<const std::uint8_t> bytes) override {
    if (!builder_.addBytes(annotation, bytes)) job_.useUp();
  }
  void settled(std::uint64_t watermark) override {
    if (watermark <= shown_) return;
    const std::chrono::nanoseconds now = shared_.clock();
    if (!pacer_.due(now) || shared_.cancel.stop_requested()) return;
    shown_ = watermark;
    snapshot(watermark);
    pacer_.taken(now, shared_.clock());
  }
  void start() { pacer_ = SnapshotPacer(shared_.clock()); }
  std::expected<annotation_groups::AnnotationGroups, annotation_groups::GroupsRefusal> finish() {
    return builder_.finish();
  }
  annotation_groups::AnnotationMemory& memory() { return share_; }

 private:
  void giveBackSnapshot() {
    if (!charge_) return;
    charge_->share.giveBack();
    charge_.reset();
  }

  void snapshot(std::uint64_t p) {
    giveBackSnapshot();
    std::shared_ptr<SnapshotCharge> charge;
    try {
      charge = std::make_shared<SnapshotCharge>(shared_.memory);
    } catch (const std::bad_alloc&) {
      return;
    }
    route_.routeTo(charge->share);
    auto groups = builder_.snapshot(p);
    route_.routeTo(share_);
    if (!groups) return;
    std::shared_ptr<const HeldSnapshot> held;
    try {
      held = free_worker::sharedFreedElsewhere(std::make_unique<const HeldSnapshot>(std::move(*groups), charge));
    } catch (const std::bad_alloc&) {
      charge->share.release(groups->memoryBytes());
      return;
    }
    try {
      auto progress = std::make_shared<const DecodeProgress>(
        DecodeProgress{p, captureSamples_, std::shared_ptr<const DecodedAnnotations>(held, &held->annotations)});
      std::lock_guard<std::mutex> lock(shared_.progressMutex);
      if (shared_.cancel.stop_requested()) return;
      postProgress(shared_.queue, shared_.run, index_, std::move(progress));
    } catch (const std::exception&) {
      return;
    }
    charge_ = std::move(charge);
  }

  RunShared& shared_;
  const std::size_t index_;
  const std::uint64_t captureSamples_;
  decode::JobMemory& job_;
  MemoryShare share_;
  RoutedMemory route_;
  annotation_groups::AnnotationGroupsBuilder builder_;
  SnapshotPacer pacer_;
  std::uint64_t shown_ = 0;
  std::shared_ptr<SnapshotCharge> charge_;
};

decode::ChainPlan independent(std::vector<ConfiguredDecoderRun> decoders) {
  decode::ChainPlan plan;
  for (ConfiguredDecoderRun& d : decoders) {
    std::string id = d.decoder->name();
    plan.instances.push_back({{}, std::move(id), std::move(d.decoder), {}, {}});
  }
  return plan;
}

SignalViewSource borrowed(const decode::SignalView& view) {
  return [&view]() -> std::expected<std::shared_ptr<const decode::SignalView>, std::string> {
    return std::shared_ptr<const decode::SignalView>(std::shared_ptr<void>(), &view);
  };
}

struct Slot {
  std::optional<MemoryShare> besideResults;
  std::optional<decode::JobMemory> job;
  std::string refusal;
  std::shared_ptr<const decode::CaptureSamples> samples;
  std::unique_ptr<GroupingSink> sink;
  std::shared_ptr<const DecodedAnnotations> finished;
  bool started = false;
  std::atomic<bool> posted{false};
  std::atomic<bool> stranded{false};
  std::atomic<bool> outOfBudget{false};
  std::atomic<bool> refused{false};
};

template <typename Run>
decode::ChainOutcome guarded(Run&& run) {
  try {
    return run();
  } catch (const std::bad_alloc&) {
    throw;
  } catch (const std::exception& e) {
    return std::unexpected(std::format("decoder failed: {}", e.what()));
  } catch (...) {
    return std::unexpected(std::string("decoder failed with unknown error"));
  }
}

std::vector<bool> samplesOnly(const decode::ChainPlan& plan) {
  std::vector<bool> out;
  out.reserve(plan.instances.size());
  for (const decode::ChainInstance& instance : plan.instances) {
    out.push_back(instance.decoder->reads() == decode::Reads::Samples);
  }
  return out;
}

template <typename Body>
void quietly(Body&& body) {
  try {
    body();
  } catch (...) {
  }
}

}

struct DecoderRunner::Work {
  Work(std::uint64_t runId, SignalViewSource source, bool oneView, decode::ChainPlan chain,
       gui_events::GuiEventQueue& events, DecodeMemory budget, DecodeThreadSetup threadSetup, ProgressClock clock,
       std::function<void(std::size_t)> beforeStart,
       std::shared_ptr<const LiveRunCapture> growing, std::stop_token cancel, std::stop_token endPrograms,
       std::function<void()> returnedOne)
      : views(std::move(source)),
        oneAfterAnother(oneView),
        setUp(std::move(threadSetup)),
        beforeThreadStart(std::move(beforeStart)),
        live(std::move(growing)),
        plan(std::move(chain)),
        readsSamplesOnly(samplesOnly(plan)),
        endProgram(std::move(endPrograms)),
        threadReturned(std::move(returnedOne)),
        shared{runId, events, budget.budgetBytes,
               std::make_shared<LockedMemory>(
                 budget.memory ? std::move(budget.memory)
                               : std::make_shared<annotation_groups::AnnotationBudget>(budget.budgetBytes,
                                                                                       budget.heldBytes)),
               clock ? std::move(clock) : steadyProgressClock(), std::move(cancel)},
        slots(plan.instances.size()),
        stepper(plan.instances, [this](std::size_t i) -> const decode::CaptureSamples& { return *slots[i].samples; },
                [this](std::size_t i) -> decode::AnnotationSink& { return *slots[i].sink; },
                [this](std::size_t i) -> decode::AnnotationMemory& { return *slots[i].job; }, makeHooks()) {
    for (Slot& slot : slots) {
      slot.besideResults.emplace(*shared.memory);
      slot.job.emplace(*slot.besideResults, shared.cancel);
    }
  }

  void begin() {
    if (!oneAfterAnother) {
      quietly([this] { startReady(); });
      return;
    }
    const std::lock_guard<std::mutex> lock(threadsMutex);
    threads.emplace_back([this] {
      quietly([this] { startReady(); });
      countReturned();
    });
  }

  void startReady() {
    while (!shared.cancel.stop_requested()) {
      const std::optional<decode::ChainStep> next = stepper.take();
      if (!next) return;
      const std::size_t i = next->instance;
      if (next->decodes && !oneAfterAnother) {
        if (startThread(i)) continue;
      } else if (next->decodes) {
        slots[i].refusal = prepare(i);
      }
      step(i);
    }
  }

  bool startThread(std::size_t i) {
    try {
      if (beforeThreadStart) beforeThreadStart(i);
      const std::lock_guard<std::mutex> lock(threadsMutex);
      threads.emplace_back([this, i] {
        quietly([this, i] {
          slots[i].refusal = prepare(i);
          step(i);
          startReady();
        });
        countReturned();
      });
      return true;
    } catch (const std::exception& e) {
      slots[i].refusal = std::format("decode thread could not start: {}", e.what());
      return false;
    }
  }

  void countReturned() {
    ++returned;
    if (threadReturned) threadReturned();
  }

  std::string prepare(std::size_t i) {
    try {
      if (setUp) setUp();
    } catch (const std::exception& e) {
      return std::format("decode thread set-up failed: {}", e.what());
    } catch (...) {
      return "decode thread set-up failed with unknown error";
    }
    try {
      std::shared_ptr<const decode::CaptureSamples> samples;
      if (live && readsSamplesOnly[i]) {
        samples = live->samples();
      } else {
        auto view = views();
        if (!view) return std::move(view.error());
        samples = std::move(*view);
      }
      slots[i].sink = std::make_unique<GroupingSink>(shared, i, samples->facts().total_samples, *slots[i].job);
      slots[i].samples = std::move(samples);
      return {};
    } catch (const std::bad_alloc&) {
      return "out of memory for signal view";
    } catch (const std::exception& e) {
      return std::format("decoder failed: {}", e.what());
    } catch (...) {
      return "decoder failed with unknown error";
    }
  }

  void step(std::size_t i) {
    try {
      (void)stepper.run(i);
    } catch (const std::exception& e) {
      strand(i, std::format("decoder failed: {}", e.what()));
    } catch (...) {
      strand(i, "decoder failed with unknown error");
    }
  }

  void strand(std::size_t i, const std::string& text) {
    const decode::ChainOutcome failed = std::unexpected(text);
    slots[i].stranded = true;
    postOnce(i, failed, nullptr);
    for (std::size_t j = i + 1; j < slots.size(); ++j) {
      const std::vector<decode::ChainBinding>& inputs = plan.instances[j].inputs;
      const bool reads = std::any_of(inputs.begin(), inputs.end(),
                                     [this](const decode::ChainBinding& b) { return slots[b.from].stranded.load(); });
      if (!reads) continue;
      slots[j].stranded = true;
      postOnce(j, failed, nullptr);
    }
  }

  void postOnce(std::size_t i, const decode::ChainOutcome& outcome, std::shared_ptr<const DecodedAnnotations> result) {
    if (slots[i].posted.exchange(true)) return;
    quietly([&] {
      post(shared.queue, shared.run, i, outcome ? Result(std::move(result)) : Result(std::unexpected(outcome.error())));
    });
  }

  void checked(std::size_t i, const std::optional<std::string>& refusal) {
    if (refusal) slots[i].refused = true;
    if (shared.cancel.stop_requested()) return;
    postChecked(shared.queue, shared.run, i, refusal);
  }

  bool refusedOrReadsRefused(std::size_t i) const {
    const std::vector<decode::ChainBinding>& inputs = plan.instances[i].inputs;
    return slots[i].refused ||
           std::any_of(inputs.begin(), inputs.end(), [this](const decode::ChainBinding& b) { return slots[b.from].refused.load(); });
  }

  decode::ChainOutcome store(std::size_t i, decode::Decoder& decoder, decode::ChainOutcome outcome) {
    using Reason = annotation_groups::GroupsRefusal::Reason;
    Slot& slot = slots[i];
    const auto outOfBudget = [&](const annotation_groups::GroupsRefusal& refusal) {
      slot.outOfBudget = true;
      return std::unexpected(budgetFailureText(decoder, refusal, shared.memory->limitWithin(shared.budgetBytes)));
    };
    if (!outcome && !slot.job->isUsedUp()) return outcome;
    auto groups = slot.sink->finish();
    if (!groups) return outOfBudget(groups.error());
    const std::size_t bytes = groups->memoryBytes();
    const std::size_t stored = groups->size();
    if (slot.job->isUsedUp()) {
      slot.sink->memory().release(bytes);
      return outOfBudget({Reason::OverBudget, stored});
    }
    try {
      slot.finished = free_worker::sharedFreedElsewhere(std::make_unique<const DecodedAnnotations>(std::move(*groups)));
    } catch (const std::bad_alloc&) {
      slot.sink->memory().release(bytes);
      return outOfBudget({Reason::OutOfMemory, stored});
    }
    return {};
  }

  decode::ChainRunHooks makeHooks() {
    decode::ChainRunHooks hooks;
    hooks.before_instance = [this](std::size_t i) -> decode::ChainOutcome {
      Slot& slot = slots[i];
      if (shared.cancel.stop_requested()) return std::unexpected(std::string("cancelled"));
      if (!slot.refusal.empty()) return std::unexpected(slot.refusal);
      decode::JobWatch watch = slot.job->watch(shared.budgetBytes);
      watch.end_program = endProgram;
      watch.on_checked = [this, i](const std::optional<std::string>& refusal) { checked(i, refusal); };
      watch.cancel_grace = kCancelLimit;
      plan.instances[i].decoder->watchJob(watch);
      slot.started = true;
      slot.sink->start();
      return {};
    };
    hooks.decode = [this](std::size_t i, decode::Decoder& decoder, const decode::Reading& reading,
                          decode::AnnotationSink& sink, decode::StreamOutputs* outputs) {
      return guarded([&] { return store(i, decoder, decoder.decode(reading, sink, outputs)); });
    };
    hooks.after_instance = [this](std::size_t i, const decode::ChainOutcome& outcome) {
      Slot& slot = slots[i];
      std::shared_ptr<const DecodedAnnotations> result = std::move(slot.finished);
      slot.sink.reset();
      slot.samples.reset();
      if (!outcome && refusedOrReadsRefused(i)) {
        slot.refused = true;
        return;
      }
      if (!outcome && slot.outOfBudget) postOverBudget(shared.queue, shared.run, i);
      if (shared.cancel.stop_requested() && (!slot.started || !outcome)) return;
      postOnce(i, outcome, std::move(result));
    };
    return hooks;
  }

  const SignalViewSource views;
  const bool oneAfterAnother;
  const DecodeThreadSetup setUp;
  const std::function<void(std::size_t)> beforeThreadStart;
  const std::shared_ptr<const LiveRunCapture> live;
  decode::ChainPlan plan;
  const std::vector<bool> readsSamplesOnly;
  const std::stop_token endProgram;
  const std::function<void()> threadReturned;
  RunShared shared;
  std::vector<Slot> slots;
  decode::ChainStepper stepper;
  std::atomic<std::size_t> returned{0};
  std::mutex threadsMutex;
  std::vector<std::thread> threads;
};

DecoderRunner::DecoderRunner(std::uint64_t run, const decode::SignalView& view,
                             std::vector<ConfiguredDecoderRun> decoders, gui_events::GuiEventQueue& queue,
                             DecodeMemory memory)
    : DecoderRunner(run, view, independent(std::move(decoders)), queue, std::move(memory)) {}

DecoderRunner::DecoderRunner(std::uint64_t run, const decode::SignalView& view, decode::ChainPlan plan,
                             gui_events::GuiEventQueue& queue, DecodeMemory memory)
    : work_(std::make_unique<Work>(run, borrowed(view), true, std::move(plan), queue, std::move(memory),
                                   DecodeThreadSetup{}, ProgressClock{}, std::function<void(std::size_t)>{}, nullptr,
                                   cancel_.get_token(), endPrograms_.get_token(), std::function<void()>{})) {
  work_->begin();
}

DecoderRunner::DecoderRunner(std::uint64_t run, SignalViewSource views, decode::ChainPlan plan,
                             gui_events::GuiEventQueue& queue, DecodeMemory memory, DecodeThreadSetup threadSetup,
                             ProgressClock clock, std::function<void(std::size_t)> beforeThreadStart,
                             std::function<void()> threadReturned)
    : work_(std::make_unique<Work>(run, std::move(views), false, std::move(plan), queue, std::move(memory),
                                   std::move(threadSetup), std::move(clock), std::move(beforeThreadStart),
                                   nullptr, cancel_.get_token(), endPrograms_.get_token(),
                                   std::move(threadReturned))) {
  work_->begin();
}

DecoderRunner::DecoderRunner(std::uint64_t run, std::shared_ptr<const LiveRunCapture> live, decode::ChainPlan plan,
                             gui_events::GuiEventQueue& queue, DecodeMemory memory, DecodeThreadSetup threadSetup,
                             ProgressClock clock, std::function<void()> threadReturned)
    : work_(std::make_unique<Work>(
        run, SignalViewSource([live, cancel = cancel_.get_token()] { return live->finishedView(cancel); }), false, std::move(plan), queue,
        std::move(memory), std::move(threadSetup), std::move(clock), std::function<void(std::size_t)>{}, live,
        cancel_.get_token(), endPrograms_.get_token(), std::move(threadReturned))) {
  work_->begin();
}

bool DecoderRunner::readsGrowingCapture(std::size_t position) const {
  return work_->live != nullptr && position < work_->readsSamplesOnly.size() && work_->readsSamplesOnly[position];
}

const std::vector<bool>& DecoderRunner::readsSamplesOnly() const { return work_->readsSamplesOnly; }

std::uint64_t DecoderRunner::buildingBytes() const { return work_->shared.memory->sharedBytes(); }

void DecoderRunner::mayStillTake(std::uint64_t bytes) { work_->shared.memory->mayStillTake(bytes); }

DecoderRunner::~DecoderRunner() {
  cancel();
  join();
}

void DecoderRunner::cancel() {
  std::lock_guard<std::mutex> lock(work_->shared.progressMutex);
  cancel_.request_stop();
}

void DecoderRunner::endPrograms() { endPrograms_.request_stop(); }

bool DecoderRunner::done() const {
  const std::lock_guard<std::mutex> lock(work_->threadsMutex);
  return work_->returned.load() == work_->threads.size();
}

void DecoderRunner::join() {
  if (!done()) wait_guard::mayWait("DecoderRunner::join");
  for (std::size_t k = 0;; ++k) {
    std::thread thread;
    {
      const std::lock_guard<std::mutex> lock(work_->threadsMutex);
      if (k == work_->threads.size()) return;
      thread = std::move(work_->threads[k]);
    }
    if (thread.joinable()) thread.join();
  }
}

}
