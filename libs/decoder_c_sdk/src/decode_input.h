/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "annotation_blocks.h"
#include "decode_ring_reader.h"
#include "bitoscope_decoder.h"
#include "bitoscope_decoder_testing.h"
#include "ipc_frame.h"

namespace bitoscope::plugin_c_sdk {

inline constexpr uint32_t kHeartbeatEvery = 1024;
inline constexpr size_t kAnnotationBatch = 1024;
inline constexpr size_t kByteBatch = 512 * 1024;
inline constexpr size_t kLongestByteValue = 1'000'000;

constexpr size_t messageBytesOf(size_t value_bytes) { return 8 + (value_bytes + 7) / 8 * 8; }

inline constexpr size_t kMessageFrameBytes = 4096;
static_assert(kAnnotationBatch * messageBytesOf(0) + (std::max)(kByteBatch, messageBytesOf(kLongestByteValue)) +
                      kMessageFrameBytes <=
                  ipc::kDefaultMaxFrameBytes,
              "one message holds each batch of byte values");
inline constexpr size_t kEmitRoom = 256;
inline constexpr uint64_t kWatermarkStride = uint64_t{1} << 16;
inline constexpr uint64_t kDefaultProgressStep = 4096;
inline constexpr size_t kItemBatch = 1024;
inline constexpr uint64_t kInputWaitSliceMs = 50;
inline constexpr uint64_t kMixedWaitSliceMs = 2;
inline constexpr size_t kMemoryItemBatch = 1024;

struct ItemBatchIn {
  std::vector<bitoscope_stream_item> items;
  bool last = false;
  uint64_t told = 0;
};

class ItemSource {
 public:
  virtual ~ItemSource() = default;
  virtual std::expected<void, std::string> request(uint32_t input) = 0;
  virtual std::expected<std::optional<ItemBatchIn>, std::string> await(uint32_t input, uint64_t wait_ms) = 0;
  virtual void awaitAny(std::span<const uint32_t> inputs, uint64_t wait_ms) = 0;
  virtual void giveOneByOne() {}
  virtual void heartbeat() {}
};

struct Marks {
  uint64_t settled = 0;
  uint64_t told = 0;
};

struct ItemInputSpec {
  std::string name;
  bool bound = false;
};

std::unique_ptr<ItemSource> memoryItems(std::vector<std::vector<bitoscope_stream_item>> items, uint64_t total_samples);

}

struct bitoscope_decode_input {
 public:
  static std::unique_ptr<bitoscope_decode_input> fromMemory(const uint8_t* const* planes, uint32_t num_channels,
                                                            uint64_t num_samples,
                                                            std::span<const bitoscope_memory_record> records);
  static std::unique_ptr<bitoscope_decode_input> fromRing(bitoscope::plugin_ring::DecodeRingReader reader);
  static std::unique_ptr<bitoscope_decode_input> fromItems(uint64_t total_samples,
                                                           std::vector<bitoscope::plugin_c_sdk::ItemInputSpec> inputs,
                                                           std::unique_ptr<bitoscope::plugin_c_sdk::ItemSource> source,
                                                           bool total_is_bound = false);
  std::expected<void, std::string> addItems(std::vector<bitoscope::plugin_c_sdk::ItemInputSpec> inputs,
                                            std::unique_ptr<bitoscope::plugin_c_sdk::ItemSource> source);

  bitoscope_decode_input(const bitoscope_decode_input&) = delete;
  bitoscope_decode_input& operator=(const bitoscope_decode_input&) = delete;
  ~bitoscope_decode_input();

  uint32_t channels() const { return channels_; }

  void countScans(uint64_t* counter) { scanned_ = counter; }
  uint64_t* scanCounter() const { return scanned_; }
  void noteScanned(uint64_t words) {
    if (scanned_ != nullptr) *scanned_ += words;
  }

  void setProgressStep(uint64_t step) { progress_step_ = step; }
  void setBound(uint64_t samples) { bound_ = samples; }
  void setLength(uint64_t samples) { length_at_least_ = samples; }
  uint64_t progressStep() const { return progress_step_; }
  uint64_t effectiveProgressStep() const {
    return progress_step_ != 0 ? progress_step_ : bitoscope::plugin_c_sdk::kDefaultProgressStep;
  }
  uint64_t watermarkStride() const {
    return progress_step_ != 0 ? progress_step_ : bitoscope::plugin_c_sdk::kWatermarkStride;
  }

  bool failed() const { return failed_; }
  const std::string& error() const { return error_; }
  void fail(std::string reason);
  void failIntegrity(std::string reason);
  bool integrityFailed() const { return integrity_; }
  void failOutOfMemory(std::string_view holding) noexcept;
  bool outOfMemory() const { return out_of_memory_; }
  void failThrown() noexcept;
  void cancel() { cancelled_.store(true, std::memory_order_relaxed); }
  void heartbeat();

  void tick() {
    if (--countdown_ == 0) beat();
  }
  void tick(uint32_t n) {
    if (countdown_ > n) {
      countdown_ -= n;
    } else {
      countdown_ = 1;
      tick();
    }
  }
  const bitoscope_span* spanAt(uint64_t sample);
  bool checkChannel(uint32_t channel);
  void releaseBefore(uint64_t sample);
  uint64_t arrived() const { return arrived_; }
  bool ended() const { return ended_; }
  void takeArrived();
  bool reaches(uint64_t samples);
  bool drain();
  const uint64_t& releasedMark() const { return mark_; }

  bool itemInput() const { return items_ != nullptr; }
  bool holdsSamples() const { return samples_; }
  bool readsRing() const { return reader_.has_value(); }
  int nextItem(uint32_t input, uint64_t until, bitoscope_stream_item* item);
  uint64_t itemsRead() const;

  void tellThrough(bitoscope_annotations* teller);
  bool telling() const { return teller_ != nullptr; }
  void reached(uint64_t sample) {
    if (teller_ != nullptr) noteReached(sample);
  }
  bool wouldWait(uint64_t sample) const;

  uint64_t waits() const { return waits_; }
  size_t windowRecords() const { return window_.size(); }

 private:
  struct Span {
    bitoscope_span view{};
    uint64_t slot = 0;
    uint64_t end() const { return view.first_sample + view.num_samples; }
  };

  bitoscope_decode_input() = default;

  void beat();
  bool fetch(uint64_t wanted);
  void hold(const bitoscope::plugin_ring::DecodeRecord& record);
  void trim();
  void letGoOfOlderHalf(uint64_t wanted);
  bool letGoOfReadUp();
  uint64_t itemsReached() const;
  void failLookBack(uint64_t sample);
  bool noSlotWaits() const;
  void noteReached(uint64_t sample);
  uint64_t seen() const;
  void tellIfDue();
  void tell();
  void takeLines(bool items_are_ahead);
  struct Stream;
  bool ask(uint32_t input);
  void hold(Stream& stream, bitoscope::plugin_c_sdk::ItemBatchIn batch);
  void finishBatch(Stream& stream);
  bool takeItems(bool decoder_is_done);
  void awaitItems();
  bool awaitStored(uint32_t input);
  bool awaitRunning(uint32_t input);
  bool passOver(uint64_t until);
  bool isSilentAsAsked(const Stream& stream) const;

  uint64_t* scanned_ = nullptr;
  uint32_t channels_ = 0;
  bool samples_ = true;
  std::deque<Span> window_;
  uint64_t window_base_ = 0;
  uint64_t hint_ = 0;
  uint64_t mark_ = 0;
  uint64_t released_by_decoder_ = 0;
  uint64_t let_go_for_ = 0;
  uint64_t arrived_ = 0;
  uint64_t length_at_least_ = 0;
  bool ended_ = false;
  bool failed_ = false;
  bool out_of_memory_ = false;
  bool integrity_ = false;
  std::string error_;
  std::atomic<bool> cancelled_{false};
  uint32_t countdown_ = bitoscope::plugin_c_sdk::kHeartbeatEvery;
  uint64_t waits_ = 0;
  uint64_t progress_step_ = 0;
  std::optional<uint64_t> bound_;
  std::optional<bitoscope::plugin_ring::DecodeRingReader> reader_;
  std::vector<std::vector<uint64_t>> storage_;
  struct Items;
  std::unique_ptr<Items> items_;
  bitoscope_annotations* teller_ = nullptr;
  uint64_t reached_ = 0;
  uint64_t next_tell_ = 0;
};

struct bitoscope_annotations {
 public:
  using Deliver = std::function<std::expected<void, std::string>(std::span<const bitoscope_annotation>,
                                                                 const bitoscope::plugin_c_sdk::Marks&)>;
  using AskOldestOpen = uint64_t (*)(void* user, uint64_t reached);
  using DeliverItems =
      std::function<std::expected<void, std::string>(uint32_t output, std::span<const bitoscope_stream_item>)>;
  using DeliverBytes = std::function<std::expected<void, std::string>(std::span<const std::vector<uint8_t>>)>;
  using CheckBatch =
      std::function<std::optional<std::string>(std::span<const bitoscope_annotation>, size_t byte_values)>;

  explicit bitoscope_annotations(bitoscope_decode_input* in, Deliver deliver = {},
                                 size_t batch = bitoscope::plugin_c_sdk::kAnnotationBatch);
  ~bitoscope_annotations();
  bitoscope_annotations(const bitoscope_annotations&) = delete;
  bitoscope_annotations& operator=(const bitoscope_annotations&) = delete;

  bitoscope_decode_input* input() const { return in_; }
  int emit(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, uint64_t value);
  bitoscope_emit_cursor* room() { return &cursor_; }
  int commitRoom();
  int emitBytes(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, std::span<const uint8_t> bytes);
  void onBytes(DeliverBytes deliver) { deliver_bytes_ = std::move(deliver); }
  void checkBatches(CheckBatch check) { check_ = std::move(check); }
  std::span<const uint8_t> collectedBytes(uint64_t reference) const;
  int settle(uint64_t sample);
  uint64_t settleDue() const;
  uint64_t settleCalls() const { return settle_calls_; }
  void startTelling(uint64_t late_samples);
  void stopTelling();
  void askOldestOpen(AskOldestOpen ask, void* user);
  void tell(uint64_t seen);
  int markEnd(uint64_t end);
  int finish();
  const bitoscope::plugin_c_sdk::AnnotationBlocks& collected() const { return collected_; }
  const std::vector<bitoscope_settled>& settles() const { return settles_; }
  const std::vector<bitoscope_settled>& tolds() const { return tolds_; }
  size_t batches() const { return batches_; }

  std::expected<void, std::string> openOutputs(std::span<const bitoscope_job_output> outputs, uint64_t samples,
                                               DeliverItems deliver = {},
                                               size_t batch = bitoscope::plugin_c_sdk::kItemBatch);
  int put(uint32_t output, const bitoscope_stream_item& item);
  bool itemsEndWithin(uint64_t samples);
  std::span<const bitoscope_stream_item> collectedItems(uint32_t output) const;

 private:
  struct Items;

  int admit(const bitoscope_annotation& a);
  int flushRoom();
  void openRoom();
  void closeRoom();
  int closed();
  int closedIfFailed(int status);
  uint64_t endLimit() const;
  bool admits(const bitoscope_annotation& a, uint64_t limit) const;
  void refuse(const bitoscope_annotation& a);
  bool handOn(size_t n);
  bool handOnItems(uint32_t output);
  void checkArrived();
  bool releaseWaiting();
  bool strideDue() const;
  uint64_t toldAt(uint64_t seen) const;

  bitoscope_decode_input* in_;
  Deliver deliver_;
  size_t batch_;
  std::vector<bitoscope_annotation> pending_;
  std::vector<bitoscope_annotation> room_;
  bitoscope_emit_cursor cursor_{};
  size_t checked_ = 0;
  bitoscope::plugin_c_sdk::AnnotationBlocks collected_;
  DeliverBytes deliver_bytes_;
  CheckBatch check_;
  std::vector<std::vector<uint8_t>> byte_values_;
  std::vector<uint64_t> byte_owners_;
  size_t pending_value_bytes_ = 0;
  std::vector<std::vector<uint8_t>> collected_bytes_;
  std::vector<bitoscope_settled> settles_;
  uint64_t handed_ = 0;
  uint64_t given_ = 0;
  uint64_t ready_ = 0;
  uint64_t passed_ = 0;
  uint64_t waiting_ = 0;
  uint64_t waiting_at_ = 0;
  size_t batches_ = 0;
  uint64_t settle_calls_ = 0;
  bool tells_ = false;
  uint64_t late_ = 0;
  uint64_t told_ = 0;
  uint64_t told_handed_ = 0;
  bool telling_now_ = false;
  AskOldestOpen ask_ = nullptr;
  void* ask_user_ = nullptr;
  std::vector<bitoscope_settled> tolds_;
  bool finished_ = false;
  std::unique_ptr<Items> items_;
};
