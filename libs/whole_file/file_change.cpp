/*
 * SPDX-License-Identifier: MIT
 */

#include "file_change.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <optional>
#include <string_view>
#include <utility>

#include "crc32c.h"
#include "path_text.h"
#include "whole_file.h"

namespace bitoscope::whole_file {

namespace {

constexpr std::string_view kNoteMark = "bitoscope change";
constexpr size_t kNumberBytes = 8;
constexpr size_t kPageHeadBytes = 2 * kNumberBytes;
constexpr size_t kNoteEndBytes = kNoteMark.size() + 3 * kNumberBytes;

void putNumber(std::vector<uint8_t>& out, uint64_t number) {
  for (size_t i = 0; i < kNumberBytes; ++i) out.push_back(static_cast<uint8_t>(number >> (8 * i)));
}

uint64_t numberAt(std::span<const uint8_t> bytes, size_t at) {
  uint64_t number = 0;
  for (size_t i = 0; i < kNumberBytes; ++i) number |= uint64_t{bytes[at + i]} << (8 * i);
  return number;
}

struct NoteEnd {
  uint64_t start = 0;
  uint64_t sizeAfter = 0;
};

std::expected<std::optional<NoteEnd>, std::error_code> findNote(const DiskFile& file, uint64_t size) {
  if (size < kNoteEndBytes) return std::nullopt;
  std::array<uint8_t, kNoteEndBytes> end{};
  const auto got = file.readAt(size - end.size(), end);
  if (!got) return std::unexpected(got.error());
  if (*got != end.size() || std::memcmp(end.data(), kNoteMark.data(), kNoteMark.size()) != 0) return std::nullopt;
  const NoteEnd found{numberAt(end, kNoteMark.size()), numberAt(end, kNoteMark.size() + kNumberBytes)};
  if (found.start > size - end.size() || found.sizeAfter > found.start) return std::nullopt;
  return found;
}

class StepRunner {
 public:
  explicit StepRunner(DiskFile& file) : file_(file) {}

  std::error_code operator()(const WriteStep& step) const { return file_.writeAt(step.at, step.bytes); }
  std::error_code operator()(const SyncStep&) const { return file_.sync(); }
  std::error_code operator()(const ResizeStep& step) const { return file_.resize(step.size); }

  std::error_code run(const std::vector<StoreStep>& steps) const {
    for (const StoreStep& step : steps) {
      if (const auto error = std::visit(*this, step)) return error;
    }
    return {};
  }

 private:
  DiskFile& file_;
};

void moveIntoPlaceNowOrWithNextChange(const StepRunner& runner, const StorePlan& plan) { (void)runner.run(plan.intoPlace); }

std::unexpected<std::string> refused(const std::filesystem::path& file, std::string_view what,
                                     const std::error_code& error) {
  return std::unexpected(std::format("{}: {}: {}", display_text::pathText(file), what, reasonText(error)));
}

}

FileChange::FileChange(std::filesystem::path path, DiskFile file, uint64_t size)
    : path_(std::move(path)), file_(std::move(file)), storedSize_(size), size_(size) {}

std::expected<FileChange, std::string> FileChange::open(const std::filesystem::path& path, Use use) {
  const bool changes = use == Use::Change;
  auto file = DiskFile::open(path, changes ? DiskFile::Use::Change : DiskFile::Use::Read);
  if (!file) return refused(path, changes ? "could not be opened for writing" : "could not be opened", file.error());
  if (!file->lock(changes ? DiskFile::Lock::Exclusive : DiskFile::Lock::Shared)) {
    return std::unexpected(std::format("{}: is used by other program", display_text::pathText(path)));
  }
  const auto size = file->size();
  if (!size) return refused(path, "could not be read", size.error());
  FileChange change(path, std::move(*file), *size);
  if (const auto taken = change.takeUnfinished(); !taken) return std::unexpected(taken.error());
  if (changes && change.foundUnfinished_) {
    if (const auto error = StepRunner(change.file_).run(change.plan().intoPlace)) {
      return refused(path, "could not be written", error);
    }
    change.storedSize_ = change.size_;
    change.pages_.clear();
  }
  return change;
}

std::expected<void, std::string> FileChange::takeUnfinished() {
  const auto end = findNote(file_, storedSize_);
  if (!end) return refused(path_, "could not be read", end.error());
  if (!*end) return {};
  const auto [start, sizeAfter] = **end;
  std::vector<uint8_t> note(static_cast<size_t>(storedSize_ - start));
  const auto got = file_.readAt(start, note);
  if (!got) return refused(path_, "could not be read", got.error());
  const std::span<const uint8_t> checked(note.data(), note.size() - kNumberBytes);
  if (*got != note.size() || numberAt(note, checked.size()) != host::crc32c(checked)) return {};

  std::span<const uint8_t> left(note.data(), note.size() - kNoteEndBytes);
  std::map<uint64_t, Page> pages;
  while (!left.empty()) {
    if (left.size() < kPageHeadBytes) return {};
    const uint64_t at = numberAt(left, 0);
    const uint64_t bytes = numberAt(left, kNumberBytes);
    left = left.subspan(kPageHeadBytes);
    if (at % kPageBytes != 0 || bytes > kPageBytes || bytes > left.size()) return {};
    std::ranges::copy(left.first(static_cast<size_t>(bytes)), pages[at].begin());
    left = left.subspan(static_cast<size_t>(bytes));
  }
  pages_ = std::move(pages);
  size_ = sizeAfter;
  foundUnfinished_ = true;
  return {};
}

std::expected<void, std::string> FileChange::read(uint64_t at, std::span<uint8_t> out) const {
  const auto got = file_.readAt(at, out);
  if (!got) return refused(path_, "could not be read", got.error());
  std::ranges::fill(out.subspan(*got), uint8_t{0});
  const uint64_t end = at + out.size();
  for (auto page = pages_.lower_bound(at - at % kPageBytes); page != pages_.end() && page->first < end; ++page) {
    const uint64_t from = (std::max)(at, page->first);
    const uint64_t to = (std::min)(end, page->first + kPageBytes);
    std::copy_n(page->second.begin() + static_cast<std::ptrdiff_t>(from - page->first), to - from,
                out.begin() + static_cast<std::ptrdiff_t>(from - at));
  }
  return {};
}

std::expected<void, std::string> FileChange::write(uint64_t at, std::span<const uint8_t> bytes) {
  size_ = (std::max)(size_, at + bytes.size());
  while (!bytes.empty()) {
    const uint64_t start = at - at % kPageBytes;
    auto page = pages_.find(start);
    if (page == pages_.end()) {
      Page whole{};
      if (auto got = read(start, whole); !got) return got;
      page = pages_.emplace(start, whole).first;
    }
    const size_t offset = static_cast<size_t>(at - start);
    const size_t count = (std::min)(bytes.size(), kPageBytes - offset);
    std::ranges::copy(bytes.first(count), page->second.begin() + static_cast<std::ptrdiff_t>(offset));
    bytes = bytes.subspan(count);
    at += count;
  }
  return {};
}

void FileChange::resize(uint64_t size) { size_ = size; }

StorePlan FileChange::plan() const {
  StorePlan plan;
  const uint64_t noteStart = (std::max)(storedSize_, size_);
  for (const auto& [at, page] : pages_) {
    if (at >= size_) break;
    const std::span<const uint8_t> bytes(page.data(), static_cast<size_t>((std::min)(uint64_t{kPageBytes}, size_ - at)));
    (at >= storedSize_ ? plan.untilSafe : plan.intoPlace).push_back(WriteStep{at, bytes});
    putNumber(plan.note, at);
    putNumber(plan.note, bytes.size());
    plan.note.insert(plan.note.end(), bytes.begin(), bytes.end());
  }
  plan.note.insert(plan.note.end(), kNoteMark.begin(), kNoteMark.end());
  putNumber(plan.note, noteStart);
  putNumber(plan.note, size_);
  putNumber(plan.note, host::crc32c(plan.note));
  plan.untilSafe.push_back(WriteStep{noteStart, plan.note});
  plan.untilSafe.push_back(ResizeStep{noteStart + plan.note.size()});
  plan.untilSafe.push_back(SyncStep{});
  plan.intoPlace.push_back(SyncStep{});
  plan.intoPlace.push_back(ResizeStep{size_});
  return plan;
}

std::expected<void, std::string> FileChange::store() {
  if (pages_.empty() && size_ == storedSize_) return {};
  const StorePlan plan = this->plan();
  const StepRunner runner(file_);
  if (const auto error = runner.run(plan.untilSafe)) {
    file_.resize(storedSize_);
    return refused(path_, "could not be written", error);
  }
  moveIntoPlaceNowOrWithNextChange(runner, plan);
  return {};
}

}
