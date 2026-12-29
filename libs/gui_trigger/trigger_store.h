/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "saved_triggers.h"
#include "trigger_json.h"

namespace bitoscope::gui_trigger {

struct TriggerListing {
  std::vector<ListedTrigger> triggers;
  bool more = false;
  std::string problem;
};

enum class Saved { Done, Exists, Changed };

struct RenamedTrigger {
  std::filesystem::path file;
  trigger_file::TriggerFile written;
};

std::expected<trigger_file::TriggerFile, std::string> loadTrigger(const std::filesystem::path& file);

TriggerListing listTriggers(const std::filesystem::path& folder);

std::expected<Saved, std::string> saveTrigger(const std::filesystem::path& file,
                                              const trigger_file::TriggerFile& trigger,
                                              const std::optional<trigger_file::TriggerFile>& known, bool replace);

std::expected<RenamedTrigger, std::string> renameTrigger(const std::filesystem::path& file, std::string_view name,
                                                         const std::optional<trigger_file::TriggerFile>& known);

std::expected<void, std::string> removeTrigger(const std::filesystem::path& file);

}
