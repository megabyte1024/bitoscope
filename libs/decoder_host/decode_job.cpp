/*
 * SPDX-License-Identifier: MIT
 */

#include "decode_job.h"

#include <algorithm>
#include <format>
#include <new>
#include <span>
#include <utility>
#include <variant>

#include "numbers_as_text.h"
#include "told_promise.h"

namespace bitoscope::decoder_host {

using display_text::withThousands;

namespace dec = ipc::decoder;

namespace {

uint64_t bytesOf(std::span<const dec::Annotation> annotations) { return annotations.size_bytes(); }

uint64_t bytesOf(std::span<const dec::StreamItem> items) { return items.size_bytes(); }

uint64_t bytesOf(std::span<const std::vector<uint8_t>> values) {
  uint64_t bytes = values.size_bytes();
  for (const std::vector<uint8_t>& value : values) bytes += value.size();
  return bytes;
}

bool showsBytesAnywhere(const dec::DecoderInfo* info) {
  return info != nullptr && std::ranges::any_of(info->annotationClasses, [](const dec::AnnotationClass& k) {
           return std::holds_alternative<dec::BytesValue>(k.format);
         });
}

}

uint64_t DecodeJob::Arrived::bytes() const {
  return sizeof(*this) + bytesOf(items) + bytesOf(annotations) + bytesOf(byte_values);
}

uint64_t DecodeJob::bytesToQueue(const dec::DecoderEvent& event) {
  if (const auto* batch = std::get_if<dec::AnnotationBatch>(&event.body)) {
    return sizeof(Arrived) + bytesOf(batch->annotations);
  }
  if (const auto* batch = std::get_if<dec::ItemBatch>(&event.body)) return sizeof(Arrived) + bytesOf(batch->items);
  if (const auto* batch = std::get_if<dec::ByteValues>(&event.body)) return bytesOf(batch->values);
  return 0;
}

DecodeJob::DecodeJob(const dec::JobSetup& setup, const DecodeJobOptions& job_options, const dec::DecoderInfo* listed)
    : options(job_options), outputs(setup.outputs), info(listed), shows_bytes(showsBytesAnywhere(listed)) {
  notes.decoder = setup.decoder;
}

bool DecodeJob::hasRoomFor(uint64_t arriving) const {
  return notes.stopped_by_host || waiting_bytes == 0 || waiting_bytes + arriving <= options.most_waiting_bytes;
}

void DecodeJob::noteUndecodable(std::string why) {
  if (!notes.undecodable) notes.undecodable = std::move(why);
}

void DecodeJob::queue(Arrived arrived, std::string_view what) {
  if (notes.stopped_by_host || notes.out_of_memory || notes.thrown) return;
  const uint64_t bytes = arrived.bytes();
  const size_t count = arrived.items.size() + arrived.annotations.size();
  try {
    waiting.push_back(std::move(arrived));
    waiting_bytes += bytes;
  } catch (const std::bad_alloc&) {
    notes.out_of_memory = std::format("out of memory queuing its {} ({} arriving); rest were discarded", what,
                                      withThousands(count));
    dropWaiting();
  }
}

void DecodeJob::dropWaiting() {
  for (const Arrived& arrived : waiting) waiting_bytes -= arrived.bytes();
  waiting.clear();
}

bool DecodeJob::isLate(const dec::Annotation& a) const {
  return a.end <= told && std::ranges::contains(options.told_rows, a.row);
}

bool DecodeJob::isLate(const dec::StreamItem& i) const { return options.on_told && i.end <= told; }

template <typename What>
void DecodeJob::noteLate(const What& what) {
  dec::DecoderInfo unlisted;
  unlisted.name = notes.decoder;
  const dec::DecoderInfo& named = info != nullptr ? *info : unlisted;
  const bool signal_over = inputs_over && lines_over;
  if (!signal_over) {
    if (!notes.told_late) notes.told_late = toldTooLateText(named, what);
  } else if (!told_after_end) {
    told_after_end = toldAfterEndText(named, what);
  }
}

void DecodeJob::leaveOutLate(std::vector<dec::Annotation>& batch, std::vector<std::vector<uint8_t>>& values) {
  if (options.told_rows.empty()) return;
  const auto late = std::ranges::find_if(batch, [this](const dec::Annotation& a) { return isLate(a); });
  if (late == batch.end()) return;
  noteLate(late->row);
  size_t next_value = 0;
  size_t kept_values = 0;
  auto kept = batch.begin();
  for (dec::Annotation a : batch) {
    const bool has_bytes = shows_bytes && showsBytes(a.cls);
    const size_t value = has_bytes ? next_value++ : 0;
    if (isLate(a)) continue;
    if (has_bytes) {
      a.value = kept_values;
      std::swap(values[kept_values++], values[value]);
    }
    *kept++ = a;
  }
  batch.erase(kept, batch.end());
  values.resize(kept_values);
}

void DecodeJob::leaveOutLate(const std::string& output, std::vector<dec::StreamItem>& items) {
  const auto late = [this](const dec::StreamItem& i) { return isLate(i); };
  if (std::ranges::none_of(items, late)) return;
  noteLate(std::string_view(output));
  std::erase_if(items, late);
}

bool DecodeJob::showsBytes(uint32_t cls) const {
  return std::ranges::any_of(info->annotationClasses, [cls](const dec::AnnotationClass& k) {
    return k.id == cls && std::holds_alternative<dec::BytesValue>(k.format);
  });
}

}
