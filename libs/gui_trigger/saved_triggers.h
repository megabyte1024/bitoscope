/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "trigger_json.h"

namespace bitoscope::gui_trigger {

inline constexpr size_t kMostListedTriggers = 1'000;

struct TriggerHome {
  std::string path;
  bool fromFile = false;
  std::optional<trigger_file::TriggerFile> file;
  std::optional<trigger_file::TriggerFile> loaded;
  bool operator==(const TriggerHome&) const = default;
};

struct MovedLine {
  std::string name;
  uint32_t channel = 0;
  uint32_t fileChannel = 0;
  bool operator==(const MovedLine&) const = default;
};

struct SharedChannel {
  std::string one;
  std::string other;
  uint32_t channel = 0;
  bool operator==(const SharedChannel&) const = default;
};

struct LaneChannels {
  std::vector<MovedLine> moved;
  std::optional<SharedChannel> shared;
  bool operator==(const LaneChannels&) const = default;
};

struct TakenTrigger {
  trigger_file::TriggerFile trigger;
  TriggerHome home;
  LaneChannels lanes;
  bool fromSignal = false;
};

struct ListedTrigger {
  std::filesystem::path file;
  std::string name;
  std::string problem;
};



std::string triggerFileName(std::string_view name);

std::string nameForFile(std::string_view name, const std::filesystem::path& file);

bool isInFolder(const std::filesystem::path& file, const std::filesystem::path& folder);

bool hasUnsavedChanges(const trigger_file::TriggerFile& trigger, const TriggerHome& home);

bool losesWork(const trigger_file::TriggerFile& trigger, const TriggerHome& home);

LaneChannels takeLaneChannels(trigger_file::TriggerFile& trigger, std::span<const std::string> givenLaneNames);

TakenTrigger takeTrigger(trigger_file::TriggerFile read, const std::filesystem::path& ownFile,
                         std::span<const std::string> givenLaneNames);

std::expected<std::optional<TakenTrigger>, std::string> takeKeptTrigger(const trigger_file::TriggerFile& own,
                                                                       const std::optional<std::string>& kept);

TakenTrigger takenFromSignal(trigger_row::RowSpec row);

bool followLanes(trigger_file::TriggerFile& trigger, TriggerHome& home, std::span<const std::string> laneNames);

void orderTriggers(std::vector<ListedTrigger>& triggers);

std::vector<std::string> listedNames(std::span<const ListedTrigger> triggers);

}
