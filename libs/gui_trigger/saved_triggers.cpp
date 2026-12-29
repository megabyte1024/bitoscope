/*
 * SPDX-License-Identifier: MIT
 */

#include "saved_triggers.h"

#include <algorithm>
#include <format>
#include <tuple>
#include <utility>

#include "lane_buttons.h"
#include "path_text.h"
#include "save_name.h"
#include "simple_trigger.h"
#include "trigger_edit.h"

namespace bitoscope::gui_trigger {

using display_text::pathText;

namespace {

constexpr std::string_view kExtension = ".json";
constexpr std::string_view kNoNameFile = "trigger";
constexpr size_t kMostStemBytes = 120;

char lowerAscii(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

std::string lowered(std::string_view text) {
  std::string out(text);
  std::ranges::transform(out, out.begin(), lowerAscii);
  return out;
}

bool isDeviceName(std::string_view stem) {
  const std::string first = lowered(stem.substr(0, stem.find('.')));
  if (first == "con" || first == "prn" || first == "aux" || first == "nul") return true;
  return first.size() == 4 && (first.starts_with("com") || first.starts_with("lpt")) && first[3] >= '1' &&
         first[3] <= '9';
}

std::string fileStem(std::string_view name) {
  std::string stem = save_name::fileSafeName(name);
  stem.erase(0, stem.find_first_not_of(". "));
  if (stem.size() > kMostStemBytes) {
    size_t end = kMostStemBytes;
    while (end > 0 && (static_cast<unsigned char>(stem[end]) & 0xC0) == 0x80) --end;
    stem.resize(end);
  }
  while (!stem.empty() && (stem.back() == '.' || stem.back() == ' ')) stem.pop_back();
  if (stem.empty()) return std::string(kNoNameFile);
  if (isDeviceName(stem)) stem.insert(0, "_");
  return stem;
}

std::optional<SharedChannel> newlyShared(std::span<const trigger_row::Line> before,
                                         std::span<const trigger_row::Line> after) {
  for (size_t i = 0; i < after.size(); ++i) {
    for (size_t j = 0; j < i; ++j) {
      if (before[i].deviceChannel == before[j].deviceChannel) continue;
      if (after[i].deviceChannel == after[j].deviceChannel) {
        return SharedChannel{after[j].name, after[i].name, after[i].deviceChannel};
      }
    }
  }
  return std::nullopt;
}

bool oneClickMakes(const trigger_file::TriggerFile& trigger) {
  const auto matches = matchesOf(trigger.row);
  if (!matches || matches->size() != 1) return false;
  const uint32_t channel = matches->front().device_channel;
  std::vector<std::string> names(channel + 1);
  names[channel] = trigger.row.lines.front().name;
  trigger_file::TriggerFile clicked;
  return setLaneButton(clicked, channel, matches->front().type, names) && clicked == trigger;
}

}

std::string triggerFileName(std::string_view name) { return std::format("{}{}", fileStem(name), kExtension); }

std::string nameForFile(std::string_view name, const std::filesystem::path& file) {
  const std::string stem = pathText(file.stem());
  return !name.empty() && stem == fileStem(name) ? std::string(name) : stem;
}

bool isInFolder(const std::filesystem::path& file, const std::filesystem::path& folder) {
  if (folder.empty()) return false;
  const std::filesystem::path inside = file.lexically_normal().lexically_relative(folder.lexically_normal() / "");
  return !inside.empty() && *inside.begin() != ".." && *inside.begin() != ".";
}

bool hasUnsavedChanges(const trigger_file::TriggerFile& trigger, const TriggerHome& home) {
  return home.loaded ? trigger != *home.loaded : trigger != trigger_file::TriggerFile{};
}

bool losesWork(const trigger_file::TriggerFile& trigger, const TriggerHome& home) {
  if (trigger.row.steps.empty() || !hasUnsavedChanges(trigger, home)) return false;
  return home.loaded || !oneClickMakes(trigger);
}

LaneChannels takeLaneChannels(trigger_file::TriggerFile& trigger, std::span<const std::string> givenLaneNames) {
  LaneChannels taken;
  std::vector<trigger_row::Line> lines = trigger.row.lines;
  for (trigger_row::Line& line : lines) {
    const bool atItsOwn = line.deviceChannel < givenLaneNames.size() && givenLaneNames[line.deviceChannel] == line.name;
    const auto lane = std::ranges::find(givenLaneNames, line.name);
    if (line.name.empty() || atItsOwn || lane == givenLaneNames.end()) continue;
    const auto channel = static_cast<uint32_t>(lane - givenLaneNames.begin());
    taken.moved.push_back({line.name, channel, line.deviceChannel});
    line.deviceChannel = channel;
  }
  if (auto shared = newlyShared(trigger.row.lines, lines)) return {.moved = {}, .shared = std::move(shared)};
  trigger.row.lines = std::move(lines);
  return taken;
}

TakenTrigger takeTrigger(trigger_file::TriggerFile read, const std::filesystem::path& ownFile,
                         std::span<const std::string> givenLaneNames) {
  TakenTrigger taken;
  taken.home.path = pathText(ownFile);
  taken.home.fromFile = true;
  if (!ownFile.empty()) taken.home.file = read;
  taken.trigger = std::move(read);
  taken.lanes = takeLaneChannels(taken.trigger, givenLaneNames);
  taken.home.loaded = taken.trigger;
  return taken;
}

std::expected<std::optional<TakenTrigger>, std::string> takeKeptTrigger(const trigger_file::TriggerFile& own,
                                                                       const std::optional<std::string>& kept) {
  if (own != trigger_file::TriggerFile{} || !kept) return std::nullopt;
  auto read = trigger_file::parseTrigger(*kept);
  if (!read) return std::unexpected(trigger_file::problemText(read.error()));
  TakenTrigger taken;
  taken.home.fromFile = true;
  taken.home.loaded = *read;
  taken.trigger = std::move(*read);
  return taken;
}

TakenTrigger takenFromSignal(trigger_row::RowSpec row) {
  TakenTrigger taken;
  taken.trigger.row = std::move(row);
  taken.home.loaded = taken.trigger;
  taken.fromSignal = true;
  return taken;
}

bool followLanes(trigger_file::TriggerFile& trigger, TriggerHome& home, std::span<const std::string> laneNames) {
  if (home.fromFile) return false;
  if (home.loaded) followLanes(*home.loaded, laneNames);
  return followLanes(trigger, laneNames);
}

void orderTriggers(std::vector<ListedTrigger>& triggers) {
  std::ranges::sort(triggers, {}, [](const ListedTrigger& one) {
    return std::tuple(lowered(one.name), pathText(one.file.filename()));
  });
}

std::vector<std::string> listedNames(std::span<const ListedTrigger> triggers) {
  std::vector<std::string> names;
  std::vector<std::string> all;
  for (const ListedTrigger& one : triggers) all.push_back(lowered(one.name));
  std::ranges::sort(all);
  for (const ListedTrigger& one : triggers) {
    const auto same = std::ranges::equal_range(all, lowered(one.name));
    names.push_back(same.size() > 1 ? std::format("{} ({})", one.name, pathText(one.file.filename())) : one.name);
  }
  return names;
}

}
