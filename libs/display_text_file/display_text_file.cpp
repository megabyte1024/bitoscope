/*
 * SPDX-License-Identifier: MIT
 */

#include "display_text_file.h"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <fstream>
#include <sstream>

#include <nlohmann/json.hpp>

#include "path_text.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#endif

namespace bitoscope::display_text_file {

using display_text::pathOf;
using display_text::pathText;

namespace {

namespace dt = bitoscope::display_text;

std::optional<std::string> environmentValue(const char* name) {
#ifdef _MSC_VER
  char* value = nullptr;
  std::size_t length = 0;
  if (_dupenv_s(&value, &length, name) != 0 || value == nullptr) return std::nullopt;
  std::string out(value);
  std::free(value);
  return out;
#else
  const char* value = std::getenv(name);
  if (value == nullptr) return std::nullopt;
  return std::string(value);
#endif
}

bool isAbsolutePosix(const std::optional<std::string>& path) {
  return path && !path->empty() && path->front() == '/';
}

}

AbbreviationFile readAbbreviations(const std::filesystem::path& path) {
  AbbreviationFile out;
  std::error_code ec;
  if (!std::filesystem::exists(path, ec)) return out;
  out.present = true;

  const std::string where = pathText(path.filename());
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    out.warnings.push_back(std::format("{} cannot be read; built-in abbreviations are used", where));
    return out;
  }
  std::ostringstream text;
  text << in.rdbuf();

  const nlohmann::json root = nlohmann::json::parse(text.str(), nullptr, false);
  if (root.is_discarded() || !root.is_object()) {
    out.warnings.push_back(std::format("{} is not JSON object; built-in abbreviations are used", where));
    return out;
  }

  const auto listed = root.find("abbreviations");
  if (listed == root.end()) {
    out.readable = true;
    return out;
  }
  if (!listed->is_array()) {
    out.warnings.push_back(std::format("{}: 'abbreviations' must be list; none read from it", where));
    return out;
  }
  out.readable = true;

  const auto dropped = [&out](std::string why) {
    out.warnings.push_back(std::move(why));
    ++out.leftOut;
  };
  for (std::size_t i = 0; i < listed->size(); ++i) {
    const nlohmann::json& entry = (*listed)[i];
    const std::string at = std::format("{}: abbreviations[{}]", where, i);
    if (!entry.is_object()) {
      dropped(std::format("{} must be object; left out", at));
      continue;
    }
    const auto upper = entry.find("upper");
    if (upper == entry.end() || !upper->is_string()) {
      dropped(std::format("{} needs 'upper' as string; left out", at));
      continue;
    }
    const std::string key = upper->get<std::string>();
    if (const auto problem = dt::problemWith({key, "", false})) {
      dropped(std::format("{}: {}; left out", at, *problem));
      continue;
    }
    const auto shown = entry.find("shown");
    if (shown != entry.end() && !shown->is_string()) {
      dropped(std::format("{}: 'shown' must be string; left out", at));
      continue;
    }
    const auto already = std::find_if(out.abbreviations.begin(), out.abbreviations.end(),
                                      [&key](const dt::Abbreviation& a) { return a.upper == key; });
    if (already != out.abbreviations.end()) {
      dropped(std::format("{}: '{}' is listed twice; later one left out", at, key));
      continue;
    }
    const auto alsoWord = entry.find("alsoWord");
    dt::Abbreviation made;
    made.upper = key;
    if (shown != entry.end()) made.shown = shown->get<std::string>();
    made.alsoWord = alsoWord != entry.end() && alsoWord->is_boolean() && alsoWord->get<bool>();
    out.abbreviations.push_back(std::move(made));
  }
  return out;
}

std::filesystem::path settingsDirectory(const SettingsFacts& facts) {
  switch (facts.platform) {
    case Platform::windows:
      if (!facts.roamingAppData || facts.roamingAppData->empty()) return {};
      return pathOf(*facts.roamingAppData) / "bitoscope";
    case Platform::linuxXdg:
      if (isAbsolutePosix(facts.xdgConfigHome)) return pathOf(*facts.xdgConfigHome) / "bitoscope";
      if (isAbsolutePosix(facts.home)) return pathOf(*facts.home) / ".config" / "bitoscope";
      return {};
    case Platform::macos:
      return {};
  }
  return {};
}

SettingsFacts systemSettingsFacts() {
  SettingsFacts facts;
#if defined(_WIN32)
  facts.platform = Platform::windows;
  PWSTR folder = nullptr;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, KF_FLAG_DONT_VERIFY, nullptr, &folder))) {
    facts.roamingAppData = pathText(folder);
  }
  CoTaskMemFree(folder);
#elif defined(__APPLE__)
  facts.platform = Platform::macos;
  facts.home = environmentValue("HOME");
#else
  facts.platform = Platform::linuxXdg;
  facts.xdgConfigHome = environmentValue("XDG_CONFIG_HOME");
  facts.home = environmentValue("HOME");
#endif
  return facts;
}

std::string abbreviationsFromEnvironment() {
  return environmentValue("BITOSCOPE_ABBREVIATIONS").value_or(std::string());
}

std::vector<std::filesystem::path> abbreviationFiles(const AbbreviationSources& sources) {
  std::vector<std::filesystem::path> files;
  if (!sources.besideProgram.empty()) files.push_back(sources.besideProgram / "abbreviations.json");
  if (!sources.settingsDirectory.empty()) files.push_back(sources.settingsDirectory / "abbreviations.json");
  if (!sources.fromEnvironment.empty()) files.push_back(pathOf(sources.fromEnvironment));
  return files;
}

ApplyResult applyAbbreviations(const AbbreviationSources& sources) {
  ApplyResult result;
  for (const std::filesystem::path& file : abbreviationFiles(sources)) {
    AbbreviationFile read = readAbbreviations(file);
    if (!read.abbreviations.empty()) dt::overrideAbbreviations(read.abbreviations);
    if (read.present && read.readable) {
      std::string line = std::format("{}: {} added", pathText(file), read.abbreviations.size());
      if (read.leftOut > 0) line += std::format(", {} left out", read.leftOut);
      result.summaries.push_back(std::move(line));
    }
    for (std::string& warning : read.warnings) result.warnings.push_back(std::move(warning));
  }
  return result;
}

std::vector<std::string> linesToShow(const ApplyResult& result, bool onlyOnProblem) {
  if (onlyOnProblem && result.warnings.empty()) return {};
  std::vector<std::string> lines = result.summaries;
  lines.insert(lines.end(), result.warnings.begin(), result.warnings.end());
  return lines;
}

}
