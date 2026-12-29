/*
 * SPDX-License-Identifier: MIT
 */

#include "match_table.h"

#include <filesystem>
#include <format>
#include <iterator>
#include <system_error>
#include <utility>

#include "match_width.h"
#include "mul_div.h"
#include "numbers_as_text.h"
#include "path_text.h"

namespace bitoscope::match_table {

namespace {

constexpr unsigned kMostSecondDecimals = 12;
constexpr uint64_t kMilliHzPerHz = 1'000;
constexpr uint64_t kPsPerSecondTimesMilli = 1'000'000'000'000'000;

unsigned decimalsOfSample(uint64_t rateMilliHz) {
  uint64_t scale = kMilliHzPerHz;
  for (unsigned decimals = 0; decimals < kMostSecondDecimals; ++decimals, scale *= 10) {
    if (scale % rateMilliHz == 0) return decimals;
  }
  return kMostSecondDecimals;
}

}

std::string MatchTime::shown(uint64_t sample) const {
  const auto ps =
      static_cast<int64_t>(fixed_math::mulDivFloor(magnitude(sample), kPsPerSecondTimesMilli, rateMilliHz));
  return display_text::formatTimePs(before(sample) ? -ps : ps);
}

MatchTable::MatchTable(std::filesystem::path target, MatchTime time)
    : target_(std::move(target)), time_(time), decimals_(decimalsOfSample(time.rateMilliHz)) {
  for (unsigned i = 0; i < decimals_; ++i) scale_ *= 10;
}

std::expected<void, std::string> MatchTable::start() {
  auto file = whole_file::WholeFile::beside(target_);
  if (!file) return std::unexpected(std::move(file.error()));
  file_.emplace(std::move(*file));
  return file_->write("number,sample,time_s,width_s\n");
}

std::expected<void, std::string> MatchTable::add(uint64_t sample, const trigger_row::BoundRow& row,
                                                 const trigger_row::LineSource& widths) {
  const auto width = trigger_row::matchWidth(row, widths, sample);
  if (!width) return std::unexpected(width.error());
  line_.clear();
  auto at = std::back_inserter(line_);
  const auto seconds = [this, &at](uint64_t samples) {
    const uint64_t scaled = samples * kMilliHzPerHz;
    const uint64_t fraction = fixed_math::mulDivFloor(scaled % time_.rateMilliHz, scale_, time_.rateMilliHz);
    std::format_to(at, "{}", scaled / time_.rateMilliHz);
    if (decimals_ != 0) std::format_to(at, ".{:0{}}", fraction, decimals_);
  };
  std::format_to(at, "{},{},{}", ++number_, sample, time_.before(sample) ? "-" : "");
  seconds(time_.magnitude(sample));
  line_ += ',';
  if (*width) seconds(**width);
  line_ += '\n';
  return file_->write(line_);
}

std::expected<void, NotWritten> MatchTable::finish(Existing existing) { return file_->finish(existing); }

std::expected<void, NotWritten> writeMatchTable(const trigger_row::BoundRow& row,
                                                const trigger_row::LineSource& search,
                                                const trigger_row::LineSource& widths,
                                                const std::filesystem::path& target, MatchTime time, Existing existing,
                                                std::stop_token stop,
                                                std::vector<const trigger_row::StoredItems*> items) {
  std::error_code error;
  if (existing == Existing::Keep && std::filesystem::exists(std::filesystem::symlink_status(target, error))) {
    constexpr bool existsAlready = true;
    return std::unexpected(NotWritten(std::format("{} exists already", display_text::pathText(target)), existsAlready));
  }
  MatchTable table(target, time);
  if (auto started = table.start(); !started) return started;
  std::expected<void, std::string> soFar;
  trigger_row::FindMatchesOptions options;
  options.mostListed = 0;
  options.match = [&](uint64_t sample) {
    if (soFar) soFar = table.add(sample, row, widths);
  };
  options.items = std::move(items);
  const auto matches = trigger_row::findMatches(row, search, options, stop);
  if (!matches) return std::unexpected(trigger_row::problemText(matches.error()));
  if (!soFar) return soFar;
  return table.finish(existing);
}

}
