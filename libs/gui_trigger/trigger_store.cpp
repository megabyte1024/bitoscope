/*
 * SPDX-License-Identifier: MIT
 */

#include "trigger_store.h"

#include <algorithm>
#include <format>
#include <fstream>
#include <new>
#include <system_error>

#include "disk_file.h"
#include "path_text.h"
#include "typed_path.h"

namespace bitoscope::gui_trigger {

using typed_text::pathOf;
using display_text::pathText;

namespace {

namespace fs = std::filesystem;
using trigger_file::TriggerFile;
using whole_file::Existing;

bool isThere(const fs::path& file) {
  std::error_code error;
  return fs::exists(file, error);
}

bool isSameFile(const fs::path& a, const fs::path& b) {
  std::error_code error;
  return fs::equivalent(a, b, error);
}

}

std::expected<TriggerFile, std::string> loadTrigger(const fs::path& file) {
  try {
    std::error_code error;
    const bool openingMayWaitForEver = !fs::is_regular_file(file, error);
    if (openingMayWaitForEver) return std::unexpected(std::string("is not file that can be read"));
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::unexpected(std::string("could not be opened"));
    std::string json(trigger_file::kMostFileBytes + 1, '\0');
    in.read(json.data(), static_cast<std::streamsize>(json.size()));
    if (in.bad()) return std::unexpected(std::string("could not be read"));
    json.resize(static_cast<size_t>(in.gcount()));
    auto parsed = trigger_file::parseDraftTrigger(json);
    if (!parsed) return std::unexpected(trigger_file::problemText(parsed.error()));
    return std::move(*parsed);
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::string("not enough memory to read trigger"));
  }
}

TriggerListing listTriggers(const fs::path& folder) {
  TriggerListing listing;
  std::vector<fs::path> files;
  std::error_code error;
  for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
    std::error_code ignored;
    if (it->path().extension() == ".json" && !it->is_directory(ignored)) files.push_back(it->path());
  }
  if (error && !whole_file::isNotThere(error)) listing.problem = whole_file::reasonText(error);
  std::ranges::sort(files);
  listing.more = files.size() > kMostListedTriggers;
  if (listing.more) files.resize(kMostListedTriggers);
  for (const fs::path& file : files) {
    const auto read = loadTrigger(file);
    std::string name = read && !read->name.empty() ? read->name : pathText(file.stem());
    listing.triggers.push_back({file, std::move(name), read ? std::string() : read.error()});
  }
  orderTriggers(listing.triggers);
  return listing;
}

std::expected<Saved, std::string> saveTrigger(const fs::path& file, const TriggerFile& trigger,
                                              const std::optional<TriggerFile>& known, bool replace) {
  Existing existing = replace ? Existing::Replace : Existing::Keep;
  if (known && !replace && isThere(file)) {
    const auto now = loadTrigger(file);
    if (!now || (*now != *known && *now != trigger)) return Saved::Changed;
    existing = Existing::Replace;
  }
  const auto written = trigger_file::writeTriggerFile(file, trigger, existing);
  if (written) return Saved::Done;
  if (written.error().existsAlready) return known ? Saved::Changed : Saved::Exists;
  return std::unexpected(written.error().why);
}

std::expected<RenamedTrigger, std::string> renameTrigger(const fs::path& file, std::string_view name,
                                                         const std::optional<TriggerFile>& known) {
  RenamedTrigger renamed{file.parent_path() / pathOf(triggerFileName(name)), {}};
  const bool there = isThere(file);
  if (there) {
    auto now = loadTrigger(file);
    if (!now) return std::unexpected(std::format("{}: {}", pathText(file.filename()), now.error()));
    renamed.written = std::move(*now);
  } else if (known) {
    renamed.written = *known;
  } else {
    return std::unexpected(std::format("{}: is not there any more", pathText(file.filename())));
  }
  renamed.written.name = name;
  const bool same = renamed.file == file || isSameFile(renamed.file, file);
  std::error_code error;
  const bool onlyCaseOfLettersChanges = same && renamed.file != file;
  if (onlyCaseOfLettersChanges) {
    fs::rename(file, renamed.file, error);
    if (error) return std::unexpected(std::format("{}: {}", pathText(file.filename()), error.message()));
  }
  const auto written =
    trigger_file::writeTriggerFile(renamed.file, renamed.written, same && there ? Existing::Replace : Existing::Keep);
  if (!written && written.error().existsAlready) {
    return std::unexpected(std::format("{} is there already: choose other name", pathText(renamed.file.filename())));
  }
  if (!written) return std::unexpected(written.error().why);
  if (!same && there) {
    fs::remove(file, error);
    if (error) return std::unexpected(std::format("{}: {}", pathText(file.filename()), error.message()));
  }
  return renamed;
}

std::expected<void, std::string> removeTrigger(const fs::path& file) {
  std::error_code error;
  fs::remove(file, error);
  if (error) return std::unexpected(std::format("{}: {}", pathText(file.filename()), error.message()));
  return {};
}

}
