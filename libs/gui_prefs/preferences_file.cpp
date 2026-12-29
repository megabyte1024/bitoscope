/*
 * SPDX-License-Identifier: MIT
 */

#include "preferences_file.h"

#include "path_text.h"
#include "preferences_json.h"

#include <algorithm>
#include <format>
#include <system_error>
#include <utility>

#include "replace_turn.h"
#include "whole_file.h"

namespace bitoscope::gui_prefs {

using display_text::pathText;

namespace {

using MaybeText = std::expected<std::optional<std::string>, std::string>;

std::string couldNotBeRead(const std::filesystem::path& path, const std::error_code& error) {
  return std::format("{}: could not be read: {}", pathText(path), whole_file::reasonText(error));
}

MaybeText readText(const std::filesystem::path& path) {
  auto text = whole_file::wholeTextOf(path);
  if (text) return std::move(*text);
  const std::error_code error = text.error();
  if (whole_file::isNotThere(error)) return std::nullopt;
  const bool staysUnreadable = !whole_file::isUsedByOther(error) &&
                               (error == std::errc::permission_denied || error == std::errc::is_a_directory);
  if (staysUnreadable) return std::string();
  return std::unexpected(couldNotBeRead(path, error));
}

Preferences withLayoutOf(const Preferences& now, Preferences known) {
  known.windowPlacements = now.windowPlacements;
  known.dockingLayout = now.dockingLayout;
  for (const auto& [name, state] : now.sessionPanelStates) {
    SessionPanelState& panel = known.sessionPanelStates[name];
    panel.propertiesWidth = state.propertiesWidth;
    panel.timingHeight = state.timingHeight;
  }
  return known;
}

}

std::expected<Preferences, std::string> loadPreferences(const std::filesystem::path& path,
                                                        std::vector<std::string>* warnings) {
  const auto text = whole_file::wholeTextOf(path);
  if (!text) return std::unexpected(std::format("{}: could not be opened", pathText(path)));
  return parsePreferences(*text, warnings);
}

StartupPreferences loadPreferencesOrDefaults(const std::filesystem::path& path) {
  StartupPreferences result;
  result.file = path;
  const auto text = whole_file::wholeTextOf(path);
  result.fileFound = text || !whole_file::isNotThere(text.error());
  if (!result.fileFound) {
    result.preferences.sessionPanels.clear();
    return result;
  }
  if (!text) {
    result.problem = couldNotBeRead(path, text.error());
    return result;
  }
  auto loaded = parsePreferences(*text, &result.warnings);
  if (loaded) {
    result.preferences = std::move(*loaded);
  } else {
    result.warnings.clear();
    result.problem = std::format("{}: {}", pathText(path), loaded.error());
  }
  return result;
}

namespace {

std::expected<whole_file::ReplaceTurn, std::string> turnFor(const std::filesystem::path& path) {
  auto turn = whole_file::ReplaceTurn::waitFor(path);
  if (turn) return std::move(*turn);
  return std::unexpected(
      std::format("{}: could not be replaced: {}", pathText(path), whole_file::reasonText(turn.error())));
}

std::filesystem::path besideAsUnreadable(const std::filesystem::path& path, int number) {
  std::filesystem::path kept = path;
  kept.replace_filename(path.stem() += number == 1 ? std::string(".unreadable") : std::format(".unreadable-{}", number));
  return kept += path.extension();
}

std::expected<std::filesystem::path, std::string> keepAsUnreadable(const std::filesystem::path& path) {
  for (int number = 1;; ++number) {
    const std::filesystem::path kept = besideAsUnreadable(path, number);
    const auto moved = whole_file::moveIntoPlace(path, kept, whole_file::Existing::Keep);
    if (!moved) return kept;
    if (moved == std::errc::file_exists) continue;
    return std::unexpected(std::format("{}: could not be renamed to {}: {}", pathText(path), pathText(kept),
                                       whole_file::reasonText(moved)));
  }
}

}

bool bringsTriggerBack(const Preferences& inFile, const std::string& session, std::string_view trigger) {
  const auto state = inFile.sessionPanelStates.find(session);
  return std::ranges::contains(inFile.sessionPanels, session) && state != inFile.sessionPanelStates.end() &&
         state->second.trigger == trigger;
}

PreferencesStore::PreferencesStore(const StartupPreferences& startup)
    : PreferencesStore(startup.file, startup.preferences) {
  layoutIsKnown_ = startup.fileFound && !startup.problem;
}

PreferencesStore::PreferencesStore(std::filesystem::path path, Preferences loaded)
    : path_(std::move(path)), told_(std::move(loaded)) {}

PreferencesStore::Stored PreferencesStore::told(const Preferences& preferences, std::string_view text, Stored result) {
  told_ = preferences;
  result.inFile = *parsePreferences(text);
  return result;
}

std::expected<PreferencesStore::Stored, std::string> PreferencesStore::store(const Preferences& preferences) {
  const std::lock_guard lock(mutex_);
  Stored result;
  while (true) {
    const MaybeText read = readText(path_);
    if (!read) return std::unexpected(read.error());
    const std::optional<std::string>& found = *read;
    std::string text;
    if (!found) {
      text = serializePreferences(preferences);
    } else if (auto merged = withChanges(*found, layoutIsKnown_ ? told_ : withLayoutOf(preferences, told_), preferences)) {
      text = std::move(*merged);
    } else {
      const auto turn = turnFor(path_);
      if (!turn) return std::unexpected(turn.error());
      if (readText(path_) != read) continue;
      auto kept = keepAsUnreadable(path_);
      if (!kept) return std::unexpected(std::move(kept.error()));
      result.unreadableKeptAs = std::move(*kept);
      continue;
    }
    if (text == found) return told(preferences, text, std::move(result));
    auto file = whole_file::WholeFile::inMadeFolder(path_);
    if (!file) return std::unexpected(std::move(file.error()));
    if (const auto written = file->write(text); !written) return std::unexpected(written.error());
    if (const auto onDisk = file->bringToDisk(); !onDisk) return std::unexpected(onDisk.error());
    if (beforeReplacingForTest) beforeReplacingForTest();
    const auto turn = turnFor(path_);
    if (!turn) return std::unexpected(turn.error());
    const bool otherWindowHasStored = readText(path_) != read;
    if (otherWindowHasStored) continue;
    if (const auto finished = file->finish(whole_file::Existing::Replace); !finished) {
      return std::unexpected(finished.error().why);
    }
    layoutIsKnown_ = layoutIsKnown_ || !found;
    return told(preferences, text, std::move(result));
  }
}

}
