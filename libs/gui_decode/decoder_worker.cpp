/*
 * SPDX-License-Identifier: MIT
 */

#include "decoder_worker.h"

#include "each_on_own_thread.h"
#include "thrown_text.h"
#include "wait_guard.h"

#include <algorithm>
#include <exception>
#include <functional>
#include <utility>
#include <vector>

namespace bitoscope::gui_decode {

namespace {

decltype(StartedPlugin::pool) startProgram(const ProgramToStart& program, std::stop_token end) {
  try {
    return program.start(std::move(end));
  } catch (const std::exception& e) {
    return std::unexpected(decoder_host::thrownText(e));
  }
}

}

DecoderWorker::DecoderWorker(std::function<DecoderStart()> find, gui_events::GuiEventQueue& queue)
    : queue_(queue), find_(std::move(find)) {
  thread_ = std::thread([this] { work(); });
}

DecoderWorker::~DecoderWorker() {
  if (!ended()) wait_guard::mayWait("DecoderWorker::~DecoderWorker");
  end();
  thread_.join();
}

DecodeRun DecoderWorker::start(RunRequest request) {
  DecodeThreadSetup threadSetup;
  {
    const std::lock_guard lock(mutex_);
    if (ending_) return {};
    ready_.byDecoder.lendTo(request.plan.instances);
    threadSetup = ready_.threadSetup;
  }
  const auto returned = [this] { notify(); };
  std::vector<bool> readsGrowing(request.plan.instances.size(), false);
  std::unique_ptr<DecoderRunner> runner;
  if (auto* live = std::get_if<std::shared_ptr<const LiveRunCapture>>(&request.capture)) {
    runner = std::make_unique<DecoderRunner>(request.run, std::move(*live), std::move(request.plan), queue_,
                                             std::move(request.memory), std::move(threadSetup), ProgressClock{}, returned);
    readsGrowing = runner->readsSamplesOnly();
  } else {
    runner = std::make_unique<DecoderRunner>(request.run, std::move(std::get<SignalViewSource>(request.capture)),
                                             std::move(request.plan), queue_, std::move(request.memory),
                                             std::move(threadSetup), ProgressClock{},
                                             std::function<void(std::size_t)>{}, returned);
  }
  {
    const std::lock_guard lock(mutex_);
    runs_[request.run].runner = std::move(runner);
  }
  notify();
  return DecodeRun(request.run, [this](std::uint64_t run) { letGo(run); }, std::move(readsGrowing));
}

void DecoderWorker::letGo(std::uint64_t run) {
  {
    const std::lock_guard lock(mutex_);
    const auto found = runs_.find(run);
    if (found == runs_.end()) return;
    found->second.letGo = true;
  }
  notify();
}

void DecoderWorker::end() {
  {
    const std::lock_guard lock(mutex_);
    ending_ = true;
    for (auto& [id, run] : runs_) run.letGo = true;
  }
  notify();
}

bool DecoderWorker::ended() const {
  const std::lock_guard lock(mutex_);
  return ended_;
}

std::shared_ptr<decoder_host::TriggerDecoders> DecoderWorker::triggerDecoders() const {
  const std::lock_guard lock(mutex_);
  return ending_ ? nullptr : ready_.forTrigger;
}

std::vector<std::uint64_t> DecoderWorker::runsLeaving() const {
  const std::lock_guard lock(mutex_);
  std::vector<std::uint64_t> leaving;
  for (const auto& [id, run] : runs_) {
    if (run.letGo) leaving.push_back(id);
  }
  return leaving;
}

void DecoderWorker::lendPrograms(std::span<bitoscope::decode::ChainInstance> stack) const {
  const std::lock_guard lock(mutex_);
  ready_.byDecoder.lendTo(stack);
}

std::uint64_t DecoderWorker::leavingBytes() const {
  const std::lock_guard lock(mutex_);
  std::uint64_t bytes = 0;
  for (const auto& [id, run] : runs_) {
    if (run.letGo && run.runner) bytes += run.runner->buildingBytes();
  }
  return bytes;
}

void DecoderWorker::runsMayStillTake(std::uint64_t bytes) {
  const std::lock_guard lock(mutex_);
  std::vector<DecoderRunner*> going;
  for (const auto& [id, run] : runs_) {
    if (run.runner && !run.letGo && !run.runner->done()) going.push_back(run.runner.get());
  }
  for (DecoderRunner* runner : going) runner->mayStillTake(bytes / going.size());
}

void DecoderWorker::notify() {
  {
    const std::lock_guard lock(mutex_);
    changed_ = true;
  }
  wake_.notify_one();
}

void DecoderWorker::startPrograms(std::unique_lock<std::mutex>& lock) {
  if (find_ && !ending_) {
    lock.unlock();
    DecoderStart found = find_();
    lock.lock();
    start_ = std::move(found);
  }
  if (ending_) return;
  for (const ProgramToStart& program : start_.programs) {
    Starting& one = starting_.emplace_back();
    try {
      if (program.beforeThreadStartForTest) program.beforeThreadStartForTest();
      one.thread = std::jthread([this, &one, &program](std::stop_token end) {
        StartedPlugin started{program.name, startProgram(program, std::move(end))};
        {
          const std::lock_guard done(mutex_);
          one.started = std::move(started);
        }
        notify();
      });
    } catch (const std::exception& e) {
      one.started = StartedPlugin{program.name, std::unexpected(decoder_host::thrownText(e))};
    }
  }
  if (starting_.empty()) publish(lock);
}

void DecoderWorker::takeStarted(std::unique_lock<std::mutex>& lock) {
  bool news = false;
  for (Starting& one : starting_) {
    if (!one.started || one.taken) continue;
    one.taken = true;
    news = true;
  }
  if (news) publish(lock);
}

void DecoderWorker::publish(std::unique_lock<std::mutex>& lock) {
  std::vector<StartedPlugin> started;
  for (const Starting& one : starting_) {
    if (one.taken) started.push_back(*one.started);
  }
  lock.unlock();
  ReadyDecoders ready = readyDecoders(start_, std::move(started));
  auto catalog = std::make_shared<const DecoderCatalog>(std::move(ready.catalog));
  lock.lock();
  std::swap(ready_, ready.programs);
  const bool ending = ending_;
  lock.unlock();
  ready.programs = {};
  if (ending) {
    lock.lock();
    return;
  }
  queue_.post([catalog = std::move(catalog)](const gui_events::GuiEventHandlers& handlers) {
    if (handlers.onDecodersReady) handlers.onDecodersReady(catalog);
  });
  lock.lock();
}

void DecoderWorker::endPrograms(std::unique_lock<std::mutex>& lock) {
  std::deque<Starting> starting = std::exchange(starting_, {});
  ReadyPrograms ready = std::exchange(ready_, {});
  lock.unlock();
  ready = {};
  for (Starting& one : starting) one.thread.request_stop();
  for (Starting& one : starting) {
    if (one.thread.joinable()) one.thread.join();
  }
  std::size_t next = 0;
  bitoscope::host::eachOnOwnThread(
      starting, [](Starting& one) { one.started.reset(); },
      [this, &next] {
        if (const auto& refuses = start_.programs[next++].beforeThreadStartForTest) refuses();
      });
  lock.lock();
}

void DecoderWorker::work() {
  std::unique_lock lock(mutex_);
  startPrograms(lock);
  for (;;) {
    changed_ = false;
    takeStarted(lock);
    const std::optional<Clock::time_point> next = serve(lock);
    if (ending_ && runs_.empty()) break;
    const auto changed = [this] { return changed_; };
    if (next) {
      wake_.wait_until(lock, *next, changed);
    } else {
      wake_.wait(lock, changed);
    }
  }
  endPrograms(lock);
  ended_ = true;
  lock.unlock();
  queue_.post([](const gui_events::GuiEventHandlers& handlers) {
    if (handlers.onDecodersEnded) handlers.onDecodersEnded();
  });
}

std::optional<DecoderWorker::Clock::time_point> DecoderWorker::serve(std::unique_lock<std::mutex>& lock) {
  std::optional<Clock::time_point> next;
  for (auto entry = runs_.begin(); entry != runs_.end();) {
    Run& run = entry->second;
    if (run.runner->done()) {
      std::unique_ptr<DecoderRunner> ended = std::move(run.runner);
      const std::uint64_t id = entry->first;
      lock.unlock();
      ended.reset();
      lock.lock();
      entry = runs_.erase(entry);
      lock.unlock();
      queue_.post([id](const gui_events::GuiEventHandlers& handlers) {
        if (handlers.onDecodeRunEnded) handlers.onDecodeRunEnded(id);
      });
      lock.lock();
      continue;
    }
    if (run.letGo && !run.programsEndAt) {
      run.programsEndAt = Clock::now() + kCancelLimit;
      lock.unlock();
      run.runner->cancel();
      lock.lock();
    }
    if (run.programsEndAt && !run.programsEnded) {
      if (Clock::now() < *run.programsEndAt) {
        next = next ? (std::min)(*next, *run.programsEndAt) : *run.programsEndAt;
      } else {
        run.programsEnded = true;
        lock.unlock();
        run.runner->endPrograms();
        lock.lock();
      }
    }
    ++entry;
  }
  return next;
}

}
