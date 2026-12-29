/*
 * SPDX-License-Identifier: MIT
 */

#include "decoded_results.h"

#include <algorithm>
#include <memory>
#include <new>
#include <utility>

#include "annotation_reader.h"

namespace bitoscope::cli {

namespace ag = bitoscope::annotation_groups;

namespace {

constexpr ag::CoveragePolicy kNothingDrawn{.budgetPercent = 0};

class GroupCursor final : public decode::AnnotationCursor {
 public:
  GroupCursor(ag::AnnotationReader& reader, std::size_t group, uint32_t cls, const std::stop_token& stop)
      : reader_(&reader), stop_(&stop), group_(group), size_(reader.groups().groupSize(group)) {
    now_.row = reader.groups().groupRow(group);
    now_.cls = cls;
    load();
  }

  uint32_t row() const override { return now_.row; }
  const decode::Annotation* current() override { return index_ < size_ ? &now_ : nullptr; }
  void advance() override {
    ++index_;
    load();
  }
  std::span<const uint8_t> bytesOf(const decode::Annotation& annotation) const {
    return reader_->groups().bytesAt(group_, annotation.value);
  }

 private:
  void load() {
    if (stop_->stop_requested()) index_ = size_;
    if (index_ >= size_) return;
    now_.begin = reader_->begin(group_, index_, block_);
    now_.end = now_.begin + reader_->length(group_, index_, block_);
    now_.value = reader_->value(group_, index_, block_);
  }

  ag::AnnotationReader* reader_;
  const std::stop_token* stop_;
  ag::BlockCursor block_;
  std::size_t group_;
  std::size_t size_;
  std::size_t index_ = 0;
  decode::Annotation now_;
};

}

uint32_t EmissionOrder::trackOf(uint32_t row, uint32_t cls, uint64_t begin) {
  auto found = std::ranges::find(rows_, row, &Row::id);
  if (found == rows_.end()) found = rows_.insert(rows_.end(), Row{row, {}});
  std::vector<Track>& tracks = found->tracks;
  std::size_t least = 0;
  for (std::size_t t = tracks.size(); t-- > 0;) {
    if (tracks[t].last_begin < begin) continue;
    least = t;
    break;
  }
  const auto from = tracks.begin() + static_cast<std::ptrdiff_t>(least);
  auto track = std::ranges::find(from, tracks.end(), cls, &Track::cls);
  if (track == tracks.end()) track = tracks.insert(tracks.end(), Track{cls, begin});
  track->last_begin = (std::max)(track->last_begin, begin);
  return static_cast<uint32_t>(track - tracks.begin());
}

uint32_t EmissionOrder::classOf(uint32_t row, uint32_t track) const {
  return std::ranges::find(rows_, row, &Row::id)->tracks[track].cls;
}

DecodedResults::DecodedResults(ag::AnnotationMemory& memory, Hooks hooks)
    : memory_(memory), hooks_(std::move(hooks)), builder_(memory, kNothingDrawn) {}

DecodedResults::~DecodedResults() {
  if (groups_) memory_.release(groups_->memoryBytes());
}

template <class Store>
void DecodedResults::store(const decode::Annotation& annotation, Store store) {
  if (refusal_) return;
  try {
    if (hooks_.before_store) hooks_.before_store(stored_);
    decode::Annotation tracked = annotation;
    tracked.cls = order_.trackOf(annotation.row, annotation.cls, annotation.begin);
    if (const auto kept = store(tracked); !kept) refusal_ = kept.error();
  } catch (const std::bad_alloc&) {
    refusal_ = ag::GroupsRefusal{ag::GroupsRefusal::Reason::OutOfMemory, stored_};
  }
  if (refusal_) {
    if (hooks_.refused) hooks_.refused();
    return;
  }
  ++stored_;
}

void DecodedResults::add(std::span<const decode::Annotation> batch) {
  for (const decode::Annotation& annotation : batch) {
    store(annotation, [this](const decode::Annotation& tracked) { return builder_.add(tracked); });
  }
}

void DecodedResults::addBytes(const decode::Annotation& annotation, std::span<const uint8_t> bytes) {
  store(annotation, [this, bytes](const decode::Annotation& tracked) { return builder_.addBytes(tracked, bytes); });
}

std::expected<void, ag::GroupsRefusal> DecodedResults::finish() {
  if (refusal_) return std::unexpected(*refusal_);
  auto groups = builder_.finish();
  if (!groups) return std::unexpected(groups.error());
  groups_.emplace(std::move(*groups));
  return {};
}

std::expected<void, std::string> DecodedResults::eachInOrder(const decode::HostRows& rows, const Put& put,
                                                             const std::stop_token& stop) const {
  const auto walk = [this, &stop](const auto& visit) {
    ag::AnnotationReader reader(*groups_);
    std::vector<std::unique_ptr<GroupCursor>> cursors;
    std::vector<decode::AnnotationCursor*> all;
    for (std::size_t g = 0; g < groups_->groupCount(); ++g) {
      const uint32_t cls = order_.classOf(groups_->groupRow(g), groups_->groupClass(g));
      cursors.push_back(std::make_unique<GroupCursor>(reader, g, cls, stop));
      all.push_back(cursors.back().get());
    }
    return visit(std::span<decode::AnnotationCursor* const>(all));
  };
  if (auto checked = walk([&](auto cursors) { return decode::checkDerivedWords(cursors, rows); }); !checked) {
    return checked;
  }
  return walk([&](auto cursors) {
    return decode::eachByBeginAndRow(
        cursors, rows, [&put](const decode::Annotation& annotation, const decode::AnnotationCursor* from) {
          const auto* cursor = static_cast<const GroupCursor*>(from);
          return put(annotation, cursor != nullptr ? cursor->bytesOf(annotation) : std::span<const uint8_t>());
        });
  });
}

}
