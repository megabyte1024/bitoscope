/*
 * SPDX-License-Identifier: MIT
 */

#include "whole_file.h"

#include <algorithm>
#include <cerrno>
#include <exception>
#include <format>
#include <random>
#include <utility>

#include "path_text.h"

namespace bitoscope::whole_file {

namespace {

constexpr size_t kWrittenAtOnce = size_t{64} * 1024;

std::string freshName() {
  std::random_device random;
  const uint64_t number = (uint64_t{random()} << 32) | random();
  return std::format("bitoscope-{:016x}.tmp", number);
}

std::span<const uint8_t> bytesOf(std::string_view text) {
  return {reinterpret_cast<const uint8_t*>(text.data()), text.size()};
}

std::unexpected<std::string> refused(const std::filesystem::path& file, std::string_view what,
                                     const std::error_code& error) {
  return std::unexpected(std::format("{}: {}: {}", display_text::pathText(file), what, reasonText(error)));
}

}

std::string reasonText(const std::error_code& error) {
  if (error == std::errc::no_space_on_device) return "disk is full";
  if (error == std::errc::file_too_large) return "file is too large for this disk";
#if defined(EDQUOT)
  if (error == std::error_code(EDQUOT, std::generic_category())) return "disk quota is used up";
#endif
  if (isUsedByOther(error)) return "is used by other program";
  return error.message();
}

std::expected<WholeFile, std::string> WholeFile::beside(std::filesystem::path target) {
  std::filesystem::path temporary = target.parent_path() / freshName();
  auto file = DiskFile::open(temporary, DiskFile::Use::CreateNew);
  if (!file) return refused(target, "could not be created", file.error());
  return WholeFile(std::move(target), std::move(temporary), std::move(*file));
}

std::expected<WholeFile, std::string> WholeFile::inMadeFolder(std::filesystem::path target) {
  if (target.has_parent_path()) {
    std::error_code error;
    std::filesystem::create_directories(target.parent_path(), error);
    if (error) return refused(target.parent_path(), "could not be created", error);
  }
  return beside(std::move(target));
}

WholeFile::WholeFile(std::filesystem::path target, std::filesystem::path temporary, DiskFile file)
    : target_(std::move(target)), temporary_(std::move(temporary)), file_(std::move(file)) {}

WholeFile::WholeFile(WholeFile&& other) noexcept
    : target_(std::move(other.target_)),
      temporary_(std::exchange(other.temporary_, {})),
      file_(std::move(other.file_)),
      waiting_(std::move(other.waiting_)),
      size_(other.size_) {}

WholeFile::~WholeFile() { discard(); }

void WholeFile::discard() {
  if (temporary_.empty()) return;
  file_.close();
  std::error_code ignored;
  std::filesystem::remove(temporary_, ignored);
  temporary_.clear();
}

std::expected<void, std::string> WholeFile::write(std::string_view text) {
  waiting_.append(text);
  return waiting_.size() < kWrittenAtOnce ? std::expected<void, std::string>() : flush();
}

std::expected<void, std::string> WholeFile::flush() {
  if (auto written = writeAt(size_, bytesOf(waiting_)); !written) return written;
  waiting_.clear();
  return {};
}

std::expected<void, std::string> WholeFile::readAt(uint64_t at, std::span<uint8_t> out) const {
  const auto got = file_.readAt(at, out);
  if (!got) return refused(target_, "could not be read", got.error());
  std::ranges::fill(out.subspan(*got), uint8_t{0});
  return {};
}

std::expected<void, std::string> WholeFile::writeAt(uint64_t at, std::span<const uint8_t> bytes) {
  if (const auto error = file_.writeAt(at, bytes)) return refused(target_, "could not be written", error);
  size_ = (std::max)(size_, at + bytes.size());
  return {};
}

std::expected<void, std::string> WholeFile::resize(uint64_t size) {
  if (const auto error = file_.resize(size)) return refused(target_, "could not be written", error);
  size_ = size;
  return {};
}

std::expected<void, std::string> WholeFile::bringToDisk() {
  if (auto flushed = flush(); !flushed) return flushed;
  if (const auto error = file_.sync()) return refused(target_, "could not be written", error);
  return {};
}

std::expected<void, NotWritten> WholeFile::finish(Existing existing) {
  if (auto stored = bringToDisk(); !stored) return discard(), std::unexpected(std::move(stored.error()));
  if (const auto error = file_.close()) return discard(), refused(target_, "could not be written", error);
  const auto error = moveIntoPlace(temporary_, target_, existing);
  if (!error) return temporary_.clear(), std::expected<void, NotWritten>();
  discard();
  if (existing == Existing::Keep && error == std::errc::file_exists) {
    constexpr bool existsAlready = true;
    return std::unexpected(NotWritten(std::format("{}: exists already", display_text::pathText(target_)), existsAlready));
  }
  return refused(target_, "could not be replaced", error);
}

std::expected<std::string, std::error_code> wholeTextOf(const std::filesystem::path& path) {
  const auto file = DiskFile::open(path, DiskFile::Use::Read);
  if (!file) return std::unexpected(file.error());
  const auto size = file->size();
  if (!size) return std::unexpected(size.error());
  std::string text;
  try {
    text.resize(static_cast<size_t>(*size));
  } catch (const std::exception&) {
    return std::unexpected(std::make_error_code(std::errc::not_enough_memory));
  }
  const auto got = file->readAt(0, {reinterpret_cast<uint8_t*>(text.data()), text.size()});
  if (!got) return std::unexpected(got.error());
  text.resize(*got);
  return text;
}

std::expected<std::string, std::string> wholeTextOrReason(const std::filesystem::path& path) {
  auto text = wholeTextOf(path);
  if (text) return std::move(*text);
  return std::unexpected(std::format("cannot read {}: {}", display_text::pathText(path), reasonText(text.error())));
}

std::expected<void, NotWritten> writeWholeFile(const std::filesystem::path& target, std::string_view text,
                                               Existing existing) {
  auto file = WholeFile::inMadeFolder(target);
  if (!file) return std::unexpected(file.error());
  if (auto written = file->write(text); !written) return written;
  return file->finish(existing);
}

}
