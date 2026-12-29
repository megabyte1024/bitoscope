/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <stop_token>
#include <vector>

#include "annotation_memory.h"
#include "decode_progress.h"
#include "decoder.h"
#include "decoder_chain.h"
#include "gui_event_queue.h"
#include "signal_view_source.h"

namespace bitoscope::gui_decode {

struct ConfiguredDecoderRun {
  std::unique_ptr<bitoscope::decode::Decoder> decoder;
};

struct DecodeMemory {
  std::uint64_t budgetBytes = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t heldBytes = 0;
  std::shared_ptr<bitoscope::annotation_groups::AnnotationMemory> memory;
};

using DecodeThreadSetup = std::function<void()>;

inline constexpr std::chrono::milliseconds kCancelLimit{250};

class LiveRunCapture;

class DecoderRunner {
 public:
  DecoderRunner(std::uint64_t run, SignalViewSource views, bitoscope::decode::ChainPlan plan,
                bitoscope::gui_events::GuiEventQueue& queue, DecodeMemory memory = {},
                DecodeThreadSetup threadSetup = {}, ProgressClock clock = {},
                std::function<void(std::size_t instance)> beforeThreadStart = {},
                std::function<void()> threadReturned = {});
  DecoderRunner(std::uint64_t run, std::shared_ptr<const LiveRunCapture> live, bitoscope::decode::ChainPlan plan,
                bitoscope::gui_events::GuiEventQueue& queue, DecodeMemory memory = {},
                DecodeThreadSetup threadSetup = {}, ProgressClock clock = {}, std::function<void()> threadReturned = {});
  DecoderRunner(std::uint64_t run, const bitoscope::decode::SignalView& view, bitoscope::decode::ChainPlan plan,
                bitoscope::gui_events::GuiEventQueue& queue, DecodeMemory memory = {});
  DecoderRunner(std::uint64_t run, const bitoscope::decode::SignalView& view,
                std::vector<ConfiguredDecoderRun> decoders, bitoscope::gui_events::GuiEventQueue& queue,
                DecodeMemory memory = {});
  ~DecoderRunner();
  DecoderRunner(const DecoderRunner&) = delete;
  DecoderRunner& operator=(const DecoderRunner&) = delete;

  void cancel();
  void endPrograms();
  bool done() const;
  void join();
  bool readsGrowingCapture(std::size_t position) const;
  const std::vector<bool>& readsSamplesOnly() const;
  std::uint64_t buildingBytes() const;
  void mayStillTake(std::uint64_t bytes);

 private:
  struct Work;

  std::stop_source cancel_;
  std::stop_source endPrograms_;
  std::unique_ptr<Work> work_;
};

}
