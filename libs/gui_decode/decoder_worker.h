/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>
#include <variant>
#include <vector>

#include "decode_run.h"
#include "decoder_chain.h"
#include "decoder_runner.h"
#include "gui_decoders.h"
#include "gui_event_queue.h"
#include "live_run_capture.h"
#include "signal_view_source.h"

namespace bitoscope::gui_decode {

struct RunRequest {
  std::uint64_t run = 0;
  bitoscope::decode::ChainPlan plan;
  std::variant<SignalViewSource, std::shared_ptr<const LiveRunCapture>> capture;
  DecodeMemory memory;
};

class DecoderWorker {
 public:
  DecoderWorker(std::function<DecoderStart()> find, bitoscope::gui_events::GuiEventQueue& queue);
  ~DecoderWorker();
  DecoderWorker(const DecoderWorker&) = delete;
  DecoderWorker& operator=(const DecoderWorker&) = delete;

  [[nodiscard]] DecodeRun start(RunRequest request);
  void lendPrograms(std::span<bitoscope::decode::ChainInstance> stack) const;
  void letGo(std::uint64_t run);
  void end();

  std::shared_ptr<decoder_host::TriggerDecoders> triggerDecoders() const;
  std::vector<std::uint64_t> runsLeaving() const;
  std::uint64_t leavingBytes() const;
  void runsMayStillTake(std::uint64_t bytes);
  bool ended() const;

 private:
  using Clock = std::chrono::steady_clock;
  struct Run {
    std::unique_ptr<DecoderRunner> runner;
    bool letGo = false;
    std::optional<Clock::time_point> programsEndAt;
    bool programsEnded = false;
  };
  struct Starting {
    std::jthread thread;
    std::optional<StartedPlugin> started;
    bool taken = false;
  };

  void notify();
  void work();
  void startPrograms(std::unique_lock<std::mutex>& lock);
  void takeStarted(std::unique_lock<std::mutex>& lock);
  void publish(std::unique_lock<std::mutex>& lock);
  void endPrograms(std::unique_lock<std::mutex>& lock);
  std::optional<Clock::time_point> serve(std::unique_lock<std::mutex>& lock);

  bitoscope::gui_events::GuiEventQueue& queue_;
  const std::function<DecoderStart()> find_;
  mutable std::mutex mutex_;
  std::condition_variable wake_;
  bool changed_ = false;
  bool ending_ = false;
  bool ended_ = false;
  std::map<std::uint64_t, Run> runs_;
  DecoderStart start_;
  std::deque<Starting> starting_;
  ReadyPrograms ready_;
  std::thread thread_;
};

}
