/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "cli_units.h"
#include "ring_config.h"
#include "channel_match.h"
#include "row_spec.h"

namespace bitoscope::cli {

enum class Action {
  Listen,
  Help,
  StartCapture,
  Stop,
  PwmStart,
  PwmStop,
  FlashFirmware,
  StartProgram,
  Acquire,
  ListDevices,
  WatchDevices,
  ListProperties,
  CheckDriver,
  TriggerSchema,
  Open
};
inline constexpr Action kLastAction = Action::Open;

enum class MemoryStrategy { Chunked, Whole };

enum class OnMemoryFull { Keep, Discard };

struct TriggerOptions {
  std::vector<bitoscope::trigger::ChannelMatch> matches;
  uint32_t capture_ratio_percent = 0;
  uint64_t timeout_s = 0;
  std::optional<uint64_t> pre_samples;
  std::optional<uint64_t> pre_time_ms;
  std::optional<trigger_row::RowSpec> row;
  std::vector<trigger_items::Vocabulary> vocabularies;
  std::string name;
  std::string note;
  std::string spec;
};

PreTriggerRequest preTriggerRequest(const TriggerOptions& trigger);

struct CliOptions {
  Action action = Action::Listen;
  std::string driver;
  std::string device;
  std::string driver_dir;
  std::string check_driver;
  std::optional<std::chrono::seconds> wait{};

  uint64_t rate_hz = 0;
  uint32_t channel_mask = 0;
  uint64_t sample_limit = 0;
  bool buffered = false;
  std::chrono::seconds duration{0};
  std::map<std::string, std::string> configure;

  uint64_t sample_rate_milli_hz = 0;
  uint64_t total_samples = 0;
  std::optional<uint64_t> time_ms;
  std::optional<uint64_t> repeat;
  std::vector<Channel> channels;
  std::string output_file;
  std::optional<uint32_t> gzip_level;
  std::vector<std::string> decoders;
  std::vector<std::string> annotation_classes;
  std::string decoder_plugin;
  std::string decoder_dir;
  std::optional<std::string> decoder_script_dir;
  MemoryStrategy memory = MemoryStrategy::Chunked;
  std::optional<uint64_t> reserve_bytes;
  std::optional<uint64_t> memory_budget_bytes;
  uint32_t start_retries = 2;
  OnMemoryFull on_memory_full = OnMemoryFull::Keep;
  std::optional<TriggerOptions> trigger;
  std::string trigger_file;
  std::vector<TriggerLine> trigger_lines;
  std::string open_file;
  std::string matches_to;
  std::optional<uint64_t> open_device;
  uint64_t ring_mib = acquisition::kDefaultRingMiB;
  uint32_t pack_workers = 0;
  uint32_t clearing_workers = 1;
  bool quiet = false;

  std::string firmware_file;
  std::optional<std::string> firmware_model;
  bool confirm_unknown_file = false;
  bool confirm_other_model = false;

  uint32_t port_mask = 0;
  uint64_t freq_hz = 0;
  uint32_t duty_percent = 50;
};

inline uint32_t windowSizeForCapture(const CliOptions& opts) {
  return windowSizeForCapture(opts.trigger.has_value(), opts.sample_rate_milli_hz);
}

std::expected<TriggerSizes, std::string> triggerSizesOf(const CliOptions& opts, uint32_t samples_per_window);

std::string_view usageText();

std::expected<CliOptions, std::string> parseArgs(std::span<const std::string_view> args,
    uint32_t hardware_threads = std::thread::hardware_concurrency());

namespace detail {

inline constexpr uint64_t kMaxWholeHz = std::numeric_limits<uint64_t>::max() / 1000;

}

}
