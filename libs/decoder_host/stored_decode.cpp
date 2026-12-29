/*
 * SPDX-License-Identifier: MIT
 */

#include "stored_decode.h"

#include <algorithm>
#include <format>
#include <new>
#include <string_view>
#include <utility>

#include "annotation_budget.h"
#include "job_memory.h"
#include "numbers_as_text.h"
#include "raw_buffer_signal_view.h"

namespace bitoscope::decoder_host {

namespace {

using decode::Annotation;
using trigger_items::DecodedItem;

DecodedItem itemOf(const Annotation& a) { return {a.begin, a.end, a.row, a.cls, a.value}; }

class ItemSink final : public decode::AnnotationSink {
 public:
  ItemSink(const StoredDecode& request, const std::vector<decode::AnnotationClass>& classes,
           const decode::AnnotationBudget& budget, decode::JobMemory& memory)
      : request_(request), budget_(budget), memory_(memory) {
    for (const decode::AnnotationClass& cls : classes) {
      if (cls.role == decode::AnnotationRole::Bit) bits_.push_back(cls.id);
    }
  }

  void add(std::span<const Annotation> batch) override {
    if (!keeps_) return;
    for (const Annotation& a : batch) take(a);
  }
  bool takesBytes() const override { return true; }
  void addBytes(const Annotation& a, std::span<const uint8_t>) override { add({&a, 1}); }
  void settled(uint64_t watermark) override {
    if (!request_.progress) return;
    const uint64_t samples = request_.extent.count;
    request_.progress(((std::min)(watermark, samples) + samples * at_) / of_);
  }

  void begin(size_t decoder, size_t decoders) {
    at_ = decoder;
    of_ = decoders;
    keeps_ = decoder + 1 == decoders;
  }
  trigger_items::LoadedItems loaded() { return std::move(loaded_); }

 private:
  void take(const Annotation& a) {
    if (memory_.isUsedUp()) return;
    if (std::ranges::contains(bits_, a.cls) && !std::ranges::contains(request_.rows, a.row)) {
      if (!std::ranges::contains(loaded_.incompleteRows, a.row)) loaded_.incompleteRows.push_back(a.row);
      return;
    }
    std::vector<DecodedItem>& items = loaded_.items;
    if (items.size() == items.capacity()) {
      const uint64_t most = (budget_.limit() - budget_.held()) / sizeof(DecodedItem);
      if (items.size() >= most) {
        items = {};
        memory_.useUp();
        return;
      }
      items.reserve(static_cast<size_t>((std::min)(most, (std::max)(uint64_t{items.size()} * 2, uint64_t{64}))));
    }
    items.push_back(itemOf(a));
  }

  const StoredDecode& request_;
  const decode::AnnotationBudget& budget_;
  decode::JobMemory& memory_;
  std::vector<uint32_t> bits_;
  trigger_items::LoadedItems loaded_;
  size_t at_ = 0;
  size_t of_ = 1;
  bool keeps_ = true;
};

std::string named(const decode::ChainInstance& instance, std::string_view why) {
  const std::string head = std::format("decoder '{}': ", instance.decoder->name());
  if (why.starts_with(head)) why.remove_prefix(head.size());
  return std::format("decoder '{}': {}", instance.id, why);
}

}

std::expected<void, std::string> checkStored(std::span<const decode::ChainInstance> stack,
                                             const decode::CaptureFacts& facts) {
  for (const decode::ChainInstance& instance : stack) {
    if (const auto fits = instance.decoder->checkCapture(facts); !fits) {
      return std::unexpected(named(instance, fits.error()));
    }
  }
  return {};
}

std::expected<trigger_items::LoadedItems, std::string> decodeStored(std::span<decode::ChainInstance> stack,
                                                                    const StoredDecode& request) {
  const std::unexpected<std::string> stopped(std::string("decoding was stopped"));
  if (request.stop.stop_requested()) return stopped;
  if (stack.empty()) return std::unexpected("no decoder is given");
  const decode::ChainInstance& top = stack.back();
  const capture::ExtentTail tail =
      request.extent.first_sample + request.extent.count < request.buffer.sampleCount() ? capture::ExtentTail::Trimmed
                                                                                       : capture::ExtentTail::Exact;
  try {
    const auto view = capture::RawBufferSignalView::create(request.buffer, request.extent, tail);
    if (!view) return std::unexpected(named(top, view.error()));
    decode::AnnotationBudget budget(request.mostBytes);
    decode::JobMemory memory(budget, request.stop);
    for (const decode::ChainInstance& instance : stack) instance.decoder->watchJob(memory.watch(budget.limit()));
    ItemSink sink(request, top.decoder->annotationClasses(), budget, memory);
    const auto sinkOf = [&](size_t decoder) -> decode::AnnotationSink& {
      sink.begin(decoder, stack.size());
      return sink;
    };
    const std::vector<decode::ChainOutcome> outcomes =
        decode::runChain(stack, *view, sinkOf, [&memory](size_t) -> decode::AnnotationMemory& { return memory; });
    if (memory.isUsedUp()) {
      return std::unexpected(named(top, std::format("decoded items take more than {} bytes of memory",
                                                    display_text::withThousands(request.mostBytes))));
    }
    if (request.stop.stop_requested()) return stopped;
    for (size_t i = 0; i < stack.size(); ++i) {
      if (!outcomes[i]) return std::unexpected(named(stack[i], outcomes[i].error()));
    }
    return sink.loaded();
  } catch (const std::bad_alloc&) {
    return std::unexpected(named(top, "not enough memory for decoded items"));
  }
}

}
