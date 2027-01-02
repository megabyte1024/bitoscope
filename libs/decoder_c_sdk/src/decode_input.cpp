/*
 * SPDX-License-Identifier: MIT
 */

#include "decode_input.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <format>
#include <iterator>
#include <limits>
#include <new>
#include <string_view>
#include <utility>

#include "bitoscope_decoder_testing.h"
#include "numbers_as_text.h"
#include "out_of_memory.h"
#include "stream.h"

namespace pr = bitoscope::plugin_ring;
namespace decode = bitoscope::decode;
namespace sdk = bitoscope::plugin_c_sdk;
using bitoscope::display_text::withThousands;

namespace {

constexpr uint64_t kNoLimit = UINT64_MAX;

bool bitOf(const uint8_t* plane, uint64_t i) { return ((plane[i / 8] >> (i % 8)) & 1u) != 0; }

void exposeReadsPastEnd(uint64_t& last_word, uint64_t samples_in_it, bool last_level) {
  if (!last_level) last_word |= ~uint64_t{0} << samples_in_it;
}

std::string describe(const bitoscope_annotation& a) {
  return std::format("annotation [{}, {}) in row {}, class {}, value {}", withThousands(a.begin), withThousands(a.end),
                     a.row, a.cls, a.value);
}

std::string hostStreamFailed(uint64_t at_sample, uint64_t lost_samples, std::string_view reason) {
  return std::format("host's stream failed at sample {} ({} samples lost): {}", withThousands(at_sample),
                     withThousands(lost_samples), reason);
}

}


struct bitoscope_decode_input::Stream {
  sdk::ItemInputSpec spec;
  std::deque<sdk::ItemBatchIn> held;
  size_t pos = 0;
  bool requested = false;
  bool ended = false;
  uint64_t reached = 0;

  bool readUp() const { return !held.empty() && pos == held.front().items.size(); }
  bool waits() const { return spec.bound && !ended && held.empty(); }
};

struct bitoscope_decode_input::Items {
  Items(std::vector<sdk::ItemInputSpec> inputs, std::unique_ptr<sdk::ItemSource> from) : source(std::move(from)) {
    for (sdk::ItemInputSpec& spec : inputs) streams.emplace_back().spec = std::move(spec);
  }

  bool allEnded() const {
    return std::ranges::all_of(streams, [](const Stream& s) { return !s.spec.bound || s.ended; });
  }

  std::unique_ptr<sdk::ItemSource> source;
  std::vector<Stream> streams;
  std::vector<uint32_t> waited_for;
  uint64_t asked_until = kNoLimit;
  uint64_t read = 0;
};


std::unique_ptr<bitoscope_decode_input> bitoscope_decode_input::fromMemory(
    const uint8_t* const* planes, uint32_t num_channels, uint64_t num_samples,
    std::span<const bitoscope_memory_record> records) {
  std::unique_ptr<bitoscope_decode_input> in(new bitoscope_decode_input());
  in->channels_ = num_channels;
  in->ended_ = true;
  const auto refuse = [&in](std::string why) {
    in->fail(std::format("in-memory input cannot be made: {}", std::move(why)));
    return std::move(in);
  };
  if (num_channels == 0) return refuse("it has no channels");
  if (planes == nullptr) return refuse("no planes were given");
  for (uint32_t c = 0; c < num_channels; ++c) {
    if (planes[c] == nullptr && num_samples != 0) return refuse(std::format("channel {} has no plane", c));
  }
  const bitoscope_memory_record whole{num_samples, 0};
  if (records.empty() && num_samples != 0) records = std::span<const bitoscope_memory_record>(&whole, 1);
  uint64_t total = 0;
  for (size_t r = 0; r < records.size(); ++r) {
    if (records[r].num_samples == 0) return refuse(std::format("record {} has no samples", r));
    if (records[r].num_samples > num_samples - total) {
      return refuse(std::format("its records hold more than {} samples", withThousands(num_samples)));
    }
    total += records[r].num_samples;
  }
  if (total != num_samples) {
    return refuse(std::format("its records hold {} samples, not {} samples of planes", withThousands(total),
                              withThousands(num_samples)));
  }

  uint64_t first = 0;
  for (size_t r = 0; r < records.size(); ++r) {
    const uint64_t n = records[r].num_samples;
    Span span;
    span.view.first_sample = first;
    span.view.num_samples = n;
    span.view.released_mark = &in->mark_;
    if (records[r].skip != 0) {
      std::vector<uint64_t> levels((num_channels + 63) / 64, 0);
      for (uint32_t c = 0; c < num_channels; ++c) {
        const bool level = bitOf(planes[c], first);
        for (uint64_t i = 1; i < n; ++i) {
          if (bitOf(planes[c], first + i) != level) {
            return refuse(std::format("skip record {} (samples {} to {}) is not flat: channel {} changes at sample {}",
                                      r, withThousands(first), withThousands(first + n - 1), c,
                                      withThousands(first + i)));
          }
        }
        if (level) levels[c / 64] |= uint64_t{1} << (c % 64);
      }
      in->storage_.push_back(std::move(levels));
      span.view.levels = reinterpret_cast<const uint8_t*>(in->storage_.back().data());
    } else {
      const uint64_t words = (n + 63) / 64;
      std::vector<uint64_t> data(static_cast<size_t>(words * num_channels), 0);
      for (uint32_t c = 0; c < num_channels; ++c) {
        uint64_t* plane = data.data() + c * words;
        for (uint64_t i = 0; i < n; ++i) {
          if (bitOf(planes[c], first + i)) plane[i / 64] |= uint64_t{1} << (i % 64);
        }
        const bool last_level = bitOf(planes[c], first + n - 1);
        if (n % 64 != 0) exposeReadsPastEnd(plane[words - 1], n % 64, last_level);
      }
      in->storage_.push_back(std::move(data));
      span.view.planes = reinterpret_cast<const uint8_t*>(in->storage_.back().data());
      span.view.plane_stride = words * 8;
    }
    in->window_.push_back(span);
    first += n;
  }
  in->arrived_ = num_samples;
  return in;
}

std::unique_ptr<bitoscope_decode_input> bitoscope_decode_input::fromRing(pr::DecodeRingReader reader) {
  std::unique_ptr<bitoscope_decode_input> in(new bitoscope_decode_input());
  in->channels_ = reader.numChannels();
  in->reader_.emplace(std::move(reader));
  return in;
}

std::unique_ptr<bitoscope_decode_input> bitoscope_decode_input::fromItems(uint64_t total_samples,
                                                                         std::vector<sdk::ItemInputSpec> inputs,
                                                                         std::unique_ptr<sdk::ItemSource> source,
                                                                         bool total_is_bound) {
  std::unique_ptr<bitoscope_decode_input> in(new bitoscope_decode_input());
  in->samples_ = false;
  in->arrived_ = total_is_bound ? 0 : total_samples;
  in->ended_ = !total_is_bound;
  in->items_ = std::make_unique<Items>(std::move(inputs), std::move(source));
  return in;
}

std::expected<void, std::string> bitoscope_decode_input::addItems(std::vector<sdk::ItemInputSpec> inputs,
                                                                  std::unique_ptr<sdk::ItemSource> source) {
  if (!samples_) return std::unexpected(std::string("input holds no samples: its items are all it reads"));
  if (items_) return std::unexpected(std::string("input has its items already"));
  items_ = std::make_unique<Items>(std::move(inputs), std::move(source));
  return {};
}

int bitoscope_decode_input::nextItem(uint32_t input, uint64_t until, bitoscope_stream_item* item) {
  if (failed_) return BITOSCOPE_ERROR;
  if (!items_) {
    fail(std::format("input {} was asked for, but this job reads samples, not stream items", input));
    return BITOSCOPE_ERROR;
  }
  Items& items = *items_;
  if (input >= items.streams.size()) {
    fail(std::format("input {} was asked for, but decoder declares {}{}", input, items.streams.size(),
                     items.streams.size() == 1 ? " input" : " inputs"));
    return BITOSCOPE_ERROR;
  }
  if (item == nullptr) {
    fail("bitoscope_next_item() was given no item to fill");
    return BITOSCOPE_ERROR;
  }
  Stream& stream = items.streams[input];
  if (!stream.spec.bound) {
    fail(std::format("input '{}' is not bound in this job", stream.spec.name));
    return BITOSCOPE_ERROR;
  }
  tick();
  if (failed_) return BITOSCOPE_ERROR;
  items.asked_until = until;

  try {
    for (;;) {
      if (isSilentAsAsked(stream)) {
        *item = bitoscope_stream_item{until, until, 0, BITOSCOPE_ITEM_SILENCE, 0};
        return BITOSCOPE_OK;
      }
      if (stream.ended) return BITOSCOPE_NONE;
      if (!stream.held.empty()) {
        sdk::ItemBatchIn& front = stream.held.front();
        if (stream.pos < front.items.size()) {
          if (stream.pos == 0 && !front.last && !stream.requested && stream.held.size() == 1 && !ask(input)) {
            return BITOSCOPE_ERROR;
          }
          *item = front.items[stream.pos++];
          ++items.read;
          return BITOSCOPE_OK;
        }
        finishBatch(stream);
        if (teller_ != nullptr) tellIfDue();
        if (failed_) return BITOSCOPE_ERROR;
        continue;
      }
      if (!(teller_ != nullptr ? awaitRunning(input) : awaitStored(input))) return BITOSCOPE_ERROR;
    }
  } catch (const std::bad_alloc&) {
    failOutOfMemory(std::format("items of input '{}'", stream.spec.name));
    return BITOSCOPE_ERROR;
  }
}

bool bitoscope_decode_input::isSilentAsAsked(const Stream& stream) const {
  const uint64_t until = items_->asked_until;
  if (until == kNoLimit) return false;
  if (stream.ended) return (std::max)(arrived_, length_at_least_) >= until;
  const bool item_waits = !stream.held.empty() && !stream.readUp();
  return item_waits ? stream.held.front().items[stream.pos].end > until : stream.reached > until;
}

bool bitoscope_decode_input::ask(uint32_t input) {
  if (auto asked = items_->source->request(input); !asked) {
    fail(std::move(asked.error()));
    return false;
  }
  items_->streams[input].requested = true;
  return true;
}

void bitoscope_decode_input::hold(Stream& stream, sdk::ItemBatchIn batch) {
  if (!samples_ && !ended_) {
    arrived_ = (std::max)(arrived_, batch.told);
    for (const bitoscope_stream_item& item : batch.items) arrived_ = (std::max)(arrived_, item.end);
  }
  length_at_least_ = (std::max)(length_at_least_, batch.told);
  stream.held.push_back(std::move(batch));
  stream.requested = false;
}

void bitoscope_decode_input::finishBatch(Stream& stream) {
  const sdk::ItemBatchIn& front = stream.held.front();
  if (front.last) {
    stream.ended = true;
    if (!samples_ && items_->allEnded()) ended_ = true;
  } else if (front.told != 0) {
    stream.reached = (std::max)(stream.reached, front.told == UINT64_MAX ? UINT64_MAX : front.told + 1);
  }
  stream.held.pop_front();
  stream.pos = 0;
}

bool bitoscope_decode_input::awaitStored(uint32_t input) {
  Stream& stream = items_->streams[input];
  if (!stream.requested && !ask(input)) return false;
  for (;;) {
    if (cancelled_.load(std::memory_order_relaxed)) {
      fail(std::format("decode job was cancelled while waiting for items of input '{}'", stream.spec.name));
      return false;
    }
    if (reader_) reader_->heartbeat();
    auto got = items_->source->await(input, sdk::kInputWaitSliceMs);
    if (!got) {
      fail(std::move(got.error()));
      return false;
    }
    if (*got) {
      hold(stream, std::move(**got));
      return true;
    }
  }
}

bool bitoscope_decode_input::takeItems(bool decoder_is_done) {
  for (uint32_t i = 0; i < items_->streams.size(); ++i) {
    Stream& stream = items_->streams[i];
    if (!stream.spec.bound) continue;
    for (;;) {
      while (stream.readUp() && (decoder_is_done || stream.held.front().items.empty())) finishBatch(stream);
      if (!stream.waits()) break;
      if (!stream.requested && !ask(i)) return false;
      auto got = items_->source->await(i, 0);
      if (!got) {
        fail(std::move(got.error()));
        return false;
      }
      if (!*got) break;
      hold(stream, std::move(**got));
    }
  }
  return true;
}

void bitoscope_decode_input::awaitItems() {
  std::vector<uint32_t>& inputs = items_->waited_for;
  inputs.clear();
  for (uint32_t i = 0; i < items_->streams.size(); ++i) {
    if (items_->streams[i].waits()) inputs.push_back(i);
  }
  items_->source->awaitAny(inputs, reader_ ? sdk::kMixedWaitSliceMs : sdk::kInputWaitSliceMs);
}

bool bitoscope_decode_input::awaitRunning(uint32_t input) {
  constexpr bool kDecoderIsDone = true;
  constexpr bool kItemsAreAhead = true;
  const Stream& stream = items_->streams[input];
  for (;;) {
    if (cancelled_.load(std::memory_order_relaxed)) {
      fail(std::format("decode job was cancelled while waiting for items of input '{}'", stream.spec.name));
      return false;
    }
    if (reader_) {
      reader_->heartbeat();
      takeLines(kItemsAreAhead);
    }
    reached_ = (std::max)(reached_, arrived_);
    if (failed_ || !takeItems(kDecoderIsDone)) return false;
    if (stream.ended || !stream.held.empty() || isSilentAsAsked(stream)) return true;
    tell();
    if (failed_) return false;
    awaitItems();
  }
}

bool bitoscope_decode_input::passOver(uint64_t until) {
  constexpr bool kDecoderIsDone = true;
  constexpr bool kItemsAreAhead = true;
  items_->asked_until = kNoLimit;
  for (;;) {
    if (cancelled_.load(std::memory_order_relaxed)) {
      fail("decode job was cancelled");
      return false;
    }
    if (reader_) {
      reader_->heartbeat();
      takeLines(kItemsAreAhead);
    }
    reached_ = (std::max)(reached_, arrived_);
    if (failed_ || !takeItems(kDecoderIsDone)) return false;
    bool passed = false;
    for (Stream& stream : items_->streams) {
      if (stream.held.empty()) continue;
      items_->read += stream.held.front().items.size() - stream.pos;
      stream.pos = stream.held.front().items.size();
      passed = true;
    }
    if (passed) continue;
    const bool samples_over = !samples_ || ended_;
    if ((samples_over && items_->allEnded()) || arrived_ >= until) return true;
    tell();
    if (failed_) return false;
    awaitItems();
  }
}

uint64_t bitoscope_decode_input::itemsRead() const { return items_ ? items_->read : 0; }

bitoscope_decode_input::~bitoscope_decode_input() = default;


void bitoscope_decode_input::fail(std::string reason) {
  if (!failed_) {
    failed_ = true;
    error_ = std::move(reason);
  }
}

void bitoscope_decode_input::failIntegrity(std::string reason) {
  if (!failed_) integrity_ = true;
  fail(std::move(reason));
}

void bitoscope_decode_input::failOutOfMemory(std::string_view holding) noexcept {
  if (failed_) return;
  out_of_memory_ = true;
  try {
    fail(sdk::outOfMemoryText(holding));
  } catch (...) {
    failThrown();
  }
}

void bitoscope_decode_input::failThrown() noexcept {
  if (failed_) return;
  failed_ = true;
  try {
    error_ = "decode job failed: out of memory, or function SDK called threw";
  } catch (...) {
  }
}

void bitoscope_decode_input::beat() {
  countdown_ = sdk::kHeartbeatEvery;
  if (cancelled_.load(std::memory_order_relaxed)) {
    fail("decode job was cancelled");
    return;
  }
  heartbeat();
}

void bitoscope_decode_input::heartbeat() {
  if (reader_) {
    reader_->heartbeat();
  } else if (items_) {
    items_->source->heartbeat();
  }
}

bool bitoscope_decode_input::checkChannel(uint32_t channel) {
  if (channel < channels_) return true;
  const std::string asked = std::format("channel {} was asked for, but job binds ", channel);
  if (channels_ == 0) {
    fail(std::format("{}no channel", asked));
  } else {
    fail(std::format("{}{}{}", asked, channels_,
                     channels_ == 1 ? " channel (channel 0)" : std::format(" channels (0 to {})", channels_ - 1)));
  }
  return false;
}


const bitoscope_span* bitoscope_decode_input::spanAt(uint64_t sample) {
  if (failed_) return nullptr;
  if (!samples_) {
    fail(std::format("sample {} was asked for, but this job reads stream items, not samples", withThousands(sample)));
    return nullptr;
  }
  if (sample < mark_) {
    failLookBack(sample);
    return nullptr;
  }
  while (sample >= arrived_) {
    if (ended_ || !fetch(sample)) return nullptr;
  }
  uint64_t index = (std::max)(hint_, window_base_);
  if (index - window_base_ >= window_.size() || sample < window_[index - window_base_].view.first_sample) {
    const auto it = std::upper_bound(window_.begin(), window_.end(), sample,
                                     [](uint64_t s, const Span& span) { return s < span.view.first_sample; });
    index = window_base_ + static_cast<uint64_t>(it - window_.begin()) - (it == window_.begin() ? 0 : 1);
  } else {
    while (index - window_base_ + 1 < window_.size() && sample >= window_[index - window_base_].end()) ++index;
  }
  const Span& span = window_[index - window_base_];
  if (sample < span.view.first_sample || sample >= span.end()) {
    failIntegrity(std::format("sample {} is inside samples that arrived (to {}) but in no record input holds: input "
                              "is broken", withThousands(sample), withThousands(arrived_)));
    return nullptr;
  }
  hint_ = index;
  return &span.view;
}

bool bitoscope_decode_input::wouldWait(uint64_t sample) const {
  return sample >= arrived_ && !ended_ && !failed_ && noSlotWaits();
}

bool bitoscope_decode_input::noSlotWaits() const {
  return reader_ && reader_->ring().produced() == reader_->ring().readingSlot();
}

void bitoscope_decode_input::tellThrough(bitoscope_annotations* teller) {
  teller_ = teller;
  if (teller_ != nullptr && items_) items_->source->giveOneByOne();
}

void bitoscope_decode_input::noteReached(uint64_t sample) {
  reached_ = (std::max)(reached_, sample);
  tellIfDue();
}

uint64_t bitoscope_decode_input::seen() const {
  const uint64_t samples_seen = samples_ ? (std::min)(reached_, arrived_) : UINT64_MAX;
  return items_ ? (std::min)(samples_seen, itemsReached()) : samples_seen;
}

uint64_t bitoscope_decode_input::itemsReached() const {
  uint64_t reached = items_->asked_until;
  for (const Stream& stream : items_->streams) {
    if (stream.spec.bound) reached = (std::min)(reached, stream.reached);
  }
  return reached;
}

void bitoscope_decode_input::tellIfDue() {
  if (seen() >= next_tell_) tell();
}

void bitoscope_decode_input::tell() {
  if (failed_) return;
  const uint64_t up_to = seen();
  const uint64_t step = effectiveProgressStep();
  next_tell_ = step > UINT64_MAX - up_to ? UINT64_MAX : up_to + step;
  teller_->tell(up_to);
}

bool bitoscope_decode_input::fetch(uint64_t wanted) {
  if (!reader_) {
    ended_ = true;
    return false;
  }
  if (noSlotWaits()) {
    ++waits_;
    if (teller_ != nullptr) tell();
    if (failed_) return false;
  }
  for (;;) {
    if (cancelled_.load(std::memory_order_relaxed)) {
      fail(std::format("decode job was cancelled while waiting for sample {}", withThousands(wanted)));
      return false;
    }
    if (teller_ != nullptr && items_) {
      constexpr bool kDecoderIsDone = false;
      if (!takeItems(kDecoderIsDone)) return false;
      if (noSlotWaits()) tell();
      if (failed_) return false;
    }
    const pr::DecodeRead read = reader_->take(reader_->ring().nowMs() + sdk::kInputWaitSliceMs);
    switch (read.status) {
      case pr::DecodeReadStatus::Record:
        hold(read.record);
        return !failed_;
      case pr::DecodeReadStatus::Pending:
        continue;
      case pr::DecodeReadStatus::Ended:
        ended_ = true;
        return false;
      case pr::DecodeReadStatus::Failed:
        failIntegrity(std::format(
            "sample {} never came: {}", withThousands(wanted),
            hostStreamFailed(read.failed.at_sample, read.failed.lost_samples, read.failed.reason)));
        return false;
      case pr::DecodeReadStatus::Invalid:
        failIntegrity(std::format("host's stream is broken: {}", read.error));
        return false;
      case pr::DecodeReadStatus::WindowFull:
        letGoOfOlderHalf(wanted);
        if (failed_) return false;
        continue;
    }
  }
}

void bitoscope_decode_input::letGoOfOlderHalf(uint64_t wanted) {
  let_go_for_ = wanted;
  const size_t keep = window_.size() / 2;
  mark_ = keep == 0 ? arrived_ : window_[window_.size() - keep].view.first_sample;
  trim();
}

bool bitoscope_decode_input::letGoOfReadUp() {
  const size_t held = window_.size();
  const uint64_t newer_half = held < 2 ? arrived_ : window_[held - held / 2].view.first_sample;
  mark_ = (std::max)(mark_, (std::min)(newer_half, itemsReached()));
  let_go_for_ = arrived_;
  trim();
  return window_.size() < held;
}

void bitoscope_decode_input::failLookBack(uint64_t sample) {
  if (sample < released_by_decoder_) {
    fail(std::format("sample {} was asked for, but it is before released mark {}: decoder said it would not look back "
                     "past it (bitoscope_release_before)", withThousands(sample), withThousands(released_by_decoder_)));
    return;
  }
  fail(std::format("sample {} was asked for, but input no longer holds it: ring's window of {} slots was full, so it "
                   "let go of samples before {} to read on to sample {}; to look back this far, decoder declares "
                   "larger window (look-ahead)", withThousands(sample),
                   withThousands(reader_ ? reader_->slotCount() : 0), withThousands(mark_),
                   withThousands(let_go_for_)));
}

void bitoscope_decode_input::hold(const pr::DecodeRecord& r) {
  const uint64_t end = r.first_sample + r.num_samples;
  if (bound_ && end > *bound_) {
    failIntegrity(std::format("host's stream ran past job's bound: its record of samples {} to {} goes past {} "
                              "samples, most job's capture can hold", withThousands(r.first_sample),
                              withThousands(end - 1), withThousands(*bound_)));
    return;
  }
  Span span;
  span.view.first_sample = r.first_sample;
  span.view.num_samples = r.num_samples;
  span.view.released_mark = &mark_;
  span.slot = r.slot;
  if (r.kind == pr::DecodeRecordKind::Planes) {
    span.view.planes = r.payload.data();
    span.view.plane_stride = r.plane_stride;
  } else {
    span.view.levels = r.payload.data();
  }
  window_.push_back(span);
  arrived_ = end;
  trim();
}

void bitoscope_decode_input::trim() {
  while (!window_.empty() && window_.front().end() <= mark_) {
    window_.pop_front();
    ++window_base_;
  }
  if (!reader_) return;
  const uint64_t keep = window_.empty() ? reader_->ring().readingSlot() : window_.front().slot;
  if (auto released = reader_->releaseSlotsBefore(keep); !released) fail(released.error());
}

void bitoscope_decode_input::releaseBefore(uint64_t sample) {
  if (failed_) return;
  released_by_decoder_ = (std::max)(released_by_decoder_, sample);
  if (sample <= mark_) return;
  mark_ = sample;
  trim();
}

void bitoscope_decode_input::takeArrived() {
  constexpr bool kItemsAreAhead = false;
  takeLines(kItemsAreAhead);
}

void bitoscope_decode_input::takeLines(bool items_are_ahead) {
  if (!reader_ || ended_) return;
  while (!failed_) {
    const pr::DecodeRead read = reader_->take(reader_->ring().nowMs());
    switch (read.status) {
      case pr::DecodeReadStatus::Record:
        hold(read.record);
        continue;
      case pr::DecodeReadStatus::Ended:
        ended_ = true;
        return;
      case pr::DecodeReadStatus::Failed:
        failIntegrity(hostStreamFailed(read.failed.at_sample, read.failed.lost_samples, read.failed.reason));
        return;
      case pr::DecodeReadStatus::Invalid:
        failIntegrity(std::format("host's stream is broken: {}", read.error));
        return;
      case pr::DecodeReadStatus::WindowFull:
        if (!items_are_ahead || !letGoOfReadUp()) return;
        continue;
      case pr::DecodeReadStatus::Pending:
        return;
    }
  }
}

bool bitoscope_decode_input::reaches(uint64_t samples) {
  releaseBefore((std::numeric_limits<uint64_t>::max)());
  if (teller_ != nullptr && items_) return passOver(samples) && arrived_ >= samples;
  while (arrived_ < samples && !ended_ && !failed_) {
    if (!fetch(samples - 1)) break;
  }
  return arrived_ >= samples;
}

bool bitoscope_decode_input::drain() {
  if (teller_ != nullptr && items_) {
    releaseBefore((std::numeric_limits<uint64_t>::max)());
    return passOver(UINT64_MAX);
  }
  if (samples_) {
    releaseBefore((std::numeric_limits<uint64_t>::max)());
    while (!ended_ && !failed_) {
      reached(arrived_);
      if (!fetch(arrived_)) break;
    }
    if (!ended_ || failed_) return false;
  }
  if (items_) {
    for (uint32_t i = 0; i < items_->streams.size(); ++i) {
      if (!items_->streams[i].spec.bound) continue;
      bitoscope_stream_item item{};
      int got = BITOSCOPE_OK;
      while ((got = nextItem(i, kNoLimit, &item)) == BITOSCOPE_OK) {
      }
      if (got != BITOSCOPE_NONE) return false;
    }
  }
  return !failed_;
}



struct bitoscope_annotations::Items {
  Items(uint64_t samples, std::vector<decode::GuardedOutput> outputs, DeliverItems deliver_to, size_t batch_size)
      : pending(outputs.size()),
        collected(outputs.size()),
        deliver(std::move(deliver_to)),
        batch(batch_size == 0 ? 1 : batch_size),
        guard(samples, std::move(outputs)) {}

  std::vector<std::vector<bitoscope_stream_item>> pending;
  std::vector<std::vector<bitoscope_stream_item>> collected;
  DeliverItems deliver;
  size_t batch;
  bool anyPut = false;
  decode::StreamGuard guard;
};

bitoscope_annotations::bitoscope_annotations(bitoscope_decode_input* in, Deliver deliver, size_t batch)
    : in_(in), deliver_(std::move(deliver)), batch_(batch == 0 ? 1 : batch), room_(bitoscope::plugin_c_sdk::kEmitRoom) {
  openRoom();
}

bitoscope_annotations::~bitoscope_annotations() { stopTelling(); }

std::expected<void, std::string> bitoscope_annotations::openOutputs(std::span<const bitoscope_job_output> outputs,
                                                                    uint64_t samples, DeliverItems deliver,
                                                                    size_t batch) {
  if (items_ && items_->anyPut) return std::unexpected(std::string("outputs are set before first item"));
  std::vector<decode::GuardedOutput> guarded;
  guarded.reserve(outputs.size());
  for (const bitoscope_job_output& o : outputs) {
    decode::StreamType type = decode::StreamType::Words;
    if (o.type == BITOSCOPE_STREAM_WORDS) {
      type = decode::StreamType::Words;
    } else if (o.type == BITOSCOPE_STREAM_SPI_TRANSFERS) {
      type = decode::StreamType::SpiTransfers;
    } else if (o.type == BITOSCOPE_STREAM_PACKETS) {
      type = decode::StreamType::Packets;
    } else {
      return std::unexpected(std::format("output '{}' has stream type {}, not BITOSCOPE_STREAM_WORDS, "
                                         "BITOSCOPE_STREAM_SPI_TRANSFERS or BITOSCOPE_STREAM_PACKETS", o.name != nullptr ? o.name : "", o.type));
    }
    guarded.push_back({o.name != nullptr ? o.name : "", type, o.width, o.wanted != 0});
  }
  items_ = std::make_unique<Items>(samples, std::move(guarded), std::move(deliver), batch);
  return {};
}

int bitoscope_annotations::put(uint32_t output, const bitoscope_stream_item& item) {
  in_->tick();
  if (in_->failed()) return BITOSCOPE_ERROR;
  try {
    if (finished_) {
      in_->fail(std::format("stream item [{}, {}) of output {} was put after job finished", withThousands(item.begin),
                            withThousands(item.end), output));
      return BITOSCOPE_ERROR;
    }
    if (!items_) items_ = std::make_unique<Items>(0, std::vector<decode::GuardedOutput>{}, DeliverItems{}, 1);
    Items& items = *items_;
    items.anyPut = true;
    if (!items.guard.admit(output, decode::StreamItem{item.begin, item.end, item.value, item.kind, item.flags})) {
      in_->fail(items.guard.error());
      return BITOSCOPE_ERROR;
    }
    std::vector<bitoscope_stream_item>& pending = items.pending[output];
    pending.push_back(item);
    if (pending.size() >= items.batch && !handOnItems(output)) return BITOSCOPE_ERROR;
  } catch (const std::bad_alloc&) {
    in_->failOutOfMemory("stream items");
    return BITOSCOPE_ERROR;
  }
  return BITOSCOPE_OK;
}

bool bitoscope_annotations::itemsEndWithin(uint64_t samples) {
  if (!items_ || items_->guard.endsWithin(samples)) return true;
  in_->fail(items_->guard.error());
  return false;
}

std::span<const bitoscope_stream_item> bitoscope_annotations::collectedItems(uint32_t output) const {
  if (!items_ || output >= items_->collected.size()) return {};
  return items_->collected[output];
}

bool bitoscope_annotations::handOnItems(uint32_t output) {
  Items& items = *items_;
  std::vector<bitoscope_stream_item>& pending = items.pending[output];
  if (pending.empty()) return true;
  if (items.deliver) {
    auto sent = items.deliver(output, pending);
    if (!sent) {
      in_->fail(sent.error());
      return false;
    }
  } else {
    items.collected[output].insert(items.collected[output].end(), pending.begin(), pending.end());
  }
  pending.clear();
  return true;
}

void bitoscope_annotations::openRoom() {
  const size_t untilBatch = batch_ > checked_ ? batch_ - checked_ : 1;
  cursor_.next = room_.data();
  cursor_.limit = room_.data() + (std::min)(room_.size(), untilBatch);
}

void bitoscope_annotations::closeRoom() {
  cursor_.next = room_.data();
  cursor_.limit = room_.data();
}

int bitoscope_annotations::closed() {
  closeRoom();
  return BITOSCOPE_ERROR;
}

int bitoscope_annotations::closedIfFailed(int status) {
  return status == BITOSCOPE_OK ? status : closed();
}

int bitoscope_annotations::flushRoom() {
  return cursor_.next == room_.data() ? BITOSCOPE_OK : commitRoom();
}

int bitoscope_annotations::commitRoom() {
  if (in_->failed()) return closed();
  const size_t n = static_cast<size_t>(cursor_.next - room_.data());
  if (n == 0) return BITOSCOPE_OK;
  in_->tick(static_cast<uint32_t>(n));
  if (in_->failed()) return closed();
  try {
    const uint64_t limit = endLimit();
    for (size_t i = 0; i < n; ++i) {
      if (!admits(room_[i], limit)) {
        refuse(room_[i]);
        return closed();
      }
    }
    pending_.insert(pending_.end(), room_.begin(), room_.begin() + static_cast<std::ptrdiff_t>(n));
    checkArrived();
    const bool due = releaseWaiting() && strideDue();
    if ((checked_ >= batch_ || due) && !handOn(checked_)) return closed();
  } catch (const std::bad_alloc&) {
    in_->failOutOfMemory("annotations");
    return closed();
  }
  openRoom();
  return BITOSCOPE_OK;
}

int bitoscope_annotations::emit(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, uint64_t value) {
  if (flushRoom() != BITOSCOPE_OK) return BITOSCOPE_ERROR;
  in_->tick();
  if (in_->failed()) return closed();
  return closedIfFailed(admit(bitoscope_annotation{begin, end, row, cls, value}));
}

int bitoscope_annotations::emitBytes(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls,
                                     std::span<const uint8_t> bytes) {
  if (flushRoom() != BITOSCOPE_OK) return BITOSCOPE_ERROR;
  in_->tick();
  if (in_->failed()) return closed();
  const bitoscope_annotation a{begin, end, row, cls, 0};
  if (bytes.empty()) {
    in_->fail(std::format("annotation [{}, {}) in row {}, class {} has no bytes: bytes value needs at least one byte",
                          withThousands(begin), withThousands(end), row, cls));
    return closed();
  }
  if (bytes.size() > sdk::kLongestByteValue) {
    in_->fail(std::format("annotation [{}, {}) in row {}, class {} has {} bytes: bytes value holds at most {}",
                          withThousands(begin), withThousands(end), row, cls, withThousands(bytes.size()),
                          withThousands(sdk::kLongestByteValue)));
    return closed();
  }
  try {
    byte_values_.emplace_back(bytes.begin(), bytes.end());
    byte_owners_.push_back(handed_ + pending_.size());
    pending_value_bytes_ += bytes.size();
  } catch (const std::bad_alloc&) {
    in_->failOutOfMemory("annotations");
    return closed();
  }
  return closedIfFailed(admit(a));
}

std::span<const uint8_t> bitoscope_annotations::collectedBytes(uint64_t reference) const {
  if (reference >= collected_bytes_.size()) return {};
  return collected_bytes_[reference];
}

uint64_t bitoscope_annotations::endLimit() const {
  return in_->ended() ? in_->arrived() : UINT64_MAX;
}

bool bitoscope_annotations::admits(const bitoscope_annotation& a, uint64_t limit) const {
  return !finished_ && a.end > a.begin && a.end <= limit;
}

void bitoscope_annotations::refuse(const bitoscope_annotation& a) {
  if (finished_) {
    in_->fail(std::format("{} was emitted after job finished", describe(a)));
  } else if (a.end == a.begin) {
    in_->fail(std::format("{} is empty: it ends where it begins", describe(a)));
  } else if (a.end < a.begin) {
    in_->fail(std::format("{} ends before it begins", describe(a)));
  } else {
    in_->fail(std::format("{} ends past capture's {} samples", describe(a), withThousands(in_->arrived())));
  }
}

int bitoscope_annotations::admit(const bitoscope_annotation& a) {
  try {
    if (!admits(a, endLimit())) {
      refuse(a);
      return BITOSCOPE_ERROR;
    }
    pending_.push_back(a);
    checkArrived();
    const bool due = releaseWaiting() && strideDue();
    const bool full = checked_ >= batch_ || (checked_ != 0 && pending_value_bytes_ >= sdk::kByteBatch);
    if ((full || due) && !handOn(checked_)) return BITOSCOPE_ERROR;
  } catch (const std::bad_alloc&) {
    in_->failOutOfMemory("annotations");
    return BITOSCOPE_ERROR;
  }
  return BITOSCOPE_OK;
}

int bitoscope_annotations::settle(uint64_t sample) {
  if (flushRoom() != BITOSCOPE_OK) return BITOSCOPE_ERROR;
  ++settle_calls_;
  if (in_->failed()) return BITOSCOPE_ERROR;
  if (sample == given_) return BITOSCOPE_OK;
  const bool atEnd = in_->ended() && sample == in_->arrived();
  if (!atEnd && sample < settleDue()) return BITOSCOPE_OK;
  try {
    const uint64_t emitted = handed_ + pending_.size();
    if (!deliver_) settles_.push_back({sample, emitted});
    if (sample < given_) return BITOSCOPE_OK;
    given_ = sample;
    if (checked_ != pending_.size()) {
      waiting_ = sample;
      waiting_at_ = emitted;
      return BITOSCOPE_OK;
    }
    ready_ = sample;
    waiting_ = 0;
    if (strideDue() && !handOn(checked_)) return BITOSCOPE_ERROR;
  } catch (const std::bad_alloc&) {
    in_->failOutOfMemory("annotations");
    return BITOSCOPE_ERROR;
  }
  return BITOSCOPE_OK;
}

uint64_t bitoscope_annotations::settleDue() const {
  const uint64_t step = in_->effectiveProgressStep();
  return step > UINT64_MAX - given_ ? UINT64_MAX : given_ + step;
}

void bitoscope_annotations::startTelling(uint64_t late_samples) {
  tells_ = true;
  late_ = late_samples;
  in_->tellThrough(this);
}

void bitoscope_annotations::stopTelling() {
  if (std::exchange(tells_, false)) in_->tellThrough(nullptr);
}

void bitoscope_annotations::askOldestOpen(AskOldestOpen ask, void* user) {
  ask_ = ask;
  ask_user_ = user;
}

void bitoscope_annotations::tell(uint64_t seen) {
  if (std::exchange(telling_now_, true)) return;
  struct Done {
    bool& flag;
    ~Done() { flag = false; }
  } done{telling_now_};
  if (ask_ != nullptr && settle((std::min)(ask_(ask_user_, seen), seen)) != BITOSCOPE_OK) return;
  if (flushRoom() != BITOSCOPE_OK || in_->failed()) return;
  try {
    checkArrived();
    (void)releaseWaiting();
    if (items_) {
      for (uint32_t o = 0; o < items_->pending.size(); ++o) {
        if (!handOnItems(o)) return;
      }
    }
    told_ = (std::max)(told_, toldAt(seen));
    if (told_ != told_handed_ || checked_ != 0) (void)handOn(checked_);
  } catch (const std::bad_alloc&) {
    in_->failOutOfMemory("annotations");
  }
}

uint64_t bitoscope_annotations::toldAt(uint64_t seen) const {
  uint64_t mark = seen > late_ ? seen - late_ - 1 : 0;
  mark = (std::max)(mark, given_);
  for (size_t held = checked_; held < pending_.size(); ++held) mark = (std::min)(mark, pending_[held].end - 1);
  return mark;
}

int bitoscope_annotations::markEnd(uint64_t end) {
  if (flushRoom() != BITOSCOPE_OK) return BITOSCOPE_ERROR;
  if (in_->failed()) return BITOSCOPE_ERROR;
  if (end <= passed_ && (!tells_ || end <= told_handed_)) return BITOSCOPE_OK;
  try {
    if (!deliver_ && end > given_) settles_.push_back({end, handed_ + pending_.size()});
    given_ = (std::max)(given_, end);
    if (end > passed_) ready_ = end;
    waiting_ = 0;
    if (tells_) told_ = (std::max)(told_, end);
    if (!handOn(pending_.size())) return BITOSCOPE_ERROR;
  } catch (const std::bad_alloc&) {
    in_->failOutOfMemory("annotations");
    return BITOSCOPE_ERROR;
  }
  return BITOSCOPE_OK;
}

void bitoscope_annotations::checkArrived() {
  const uint64_t arrived = in_->arrived();
  while (checked_ < pending_.size() && pending_[checked_].end <= arrived) ++checked_;
}

bool bitoscope_annotations::releaseWaiting() {
  if (waiting_ == 0 || waiting_at_ > handed_ + checked_) return false;
  ready_ = waiting_;
  waiting_ = 0;
  return true;
}

bool bitoscope_annotations::strideDue() const {
  return ready_ - passed_ >= in_->watermarkStride();
}

int bitoscope_annotations::finish() {
  if (flushRoom() != BITOSCOPE_OK) return BITOSCOPE_ERROR;
  if (in_->failed()) return BITOSCOPE_ERROR;
  try {
    if (!finished_) {
      finished_ = true;
      askOldestOpen(nullptr, nullptr);
      uint64_t need = 0;
      for (size_t i = checked_; i < pending_.size(); ++i) need = (std::max)(need, pending_[i].end);
      if (need > in_->arrived() && !in_->reaches(need)) {
        if (in_->failed()) return BITOSCOPE_ERROR;
        for (size_t i = checked_; i < pending_.size(); ++i) {
          if (pending_[i].end > in_->arrived()) {
            in_->fail(std::format("{} ends past capture's {} samples", describe(pending_[i]),
                                  withThousands(in_->arrived())));
            return BITOSCOPE_ERROR;
          }
        }
      }
      checked_ = pending_.size();
      (void)releaseWaiting();
      if ((!pending_.empty() || ready_ != passed_) && !handOn(pending_.size())) return BITOSCOPE_ERROR;
      if (items_) {
        for (uint32_t o = 0; o < items_->pending.size(); ++o) {
          if (!handOnItems(o)) return BITOSCOPE_ERROR;
        }
      }
    }
  } catch (const std::bad_alloc&) {
    in_->failOutOfMemory("annotations and stream items");
    return BITOSCOPE_ERROR;
  }
  return in_->failed() ? BITOSCOPE_ERROR : BITOSCOPE_OK;
}

bool bitoscope_annotations::handOn(size_t n) {
  size_t withBytes = 0;
  size_t valueBytes = 0;
  for (; withBytes < byte_owners_.size() && byte_owners_[withBytes] < handed_ + n; ++withBytes) {
    valueBytes += byte_values_[withBytes].size();
  }
  for (size_t k = 0; k < withBytes; ++k) pending_[byte_owners_[k] - handed_].value = k;
  const std::span<const bitoscope_annotation> batch(pending_.data(), n);
  if (check_) {
    if (auto why = check_(batch, withBytes)) {
      in_->fail(std::move(*why));
      return false;
    }
  }
  if (withBytes != 0) {
    if (!deliver_) {
      for (size_t k = 0; k < withBytes; ++k) pending_[byte_owners_[k] - handed_].value += collected_bytes_.size();
      collected_bytes_.insert(collected_bytes_.end(), std::make_move_iterator(byte_values_.begin()),
                              std::make_move_iterator(byte_values_.begin() + static_cast<std::ptrdiff_t>(withBytes)));
    } else if (!deliver_bytes_) {
      in_->fail("annotations with bytes values cannot be sent: nothing takes their bytes");
      return false;
    } else if (auto sent = deliver_bytes_(std::span<const std::vector<uint8_t>>(byte_values_.data(), withBytes));
               !sent) {
      in_->fail(sent.error());
      return false;
    }
  }
  if (deliver_) {
    auto sent = deliver_(batch, sdk::Marks{ready_ != passed_ ? ready_ : 0, told_ != told_handed_ ? told_ : 0});
    if (!sent) {
      in_->fail(sent.error());
      return false;
    }
  } else {
    collected_.append(batch);
    if (told_ != told_handed_) tolds_.push_back({told_, handed_ + n});
  }
  passed_ = ready_;
  told_handed_ = told_;
  handed_ += n;
  ++batches_;
  pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(n));
  pending_value_bytes_ -= valueBytes;
  byte_values_.erase(byte_values_.begin(), byte_values_.begin() + static_cast<std::ptrdiff_t>(withBytes));
  byte_owners_.erase(byte_owners_.begin(), byte_owners_.begin() + static_cast<std::ptrdiff_t>(withBytes));
  checked_ -= n;
  return true;
}
