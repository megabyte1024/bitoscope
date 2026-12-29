/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "row_spec.h"
#include "whole_file.h"

namespace bitoscope::trigger_file {

struct TriggerFile {
  std::string name;
  std::string note;
  trigger_row::RowSpec row;
  bool operator==(const TriggerFile&) const = default;
};

struct FileProblem {
  std::optional<size_t> step;
  std::string text;
};

inline constexpr size_t kMostFileBytes = 1'048'576;

std::expected<TriggerFile, FileProblem> parseTrigger(std::string_view json);

std::expected<TriggerFile, FileProblem> parseDraftTrigger(std::string_view json);

std::string writeTrigger(const TriggerFile& trigger);

inline constexpr size_t kMostCaptureTextBytes = 65'536;

std::expected<std::string, std::string> captureTriggerText(const TriggerFile& trigger);

std::expected<TriggerFile, std::string> readTriggerFile(const std::filesystem::path& path);

std::expected<void, whole_file::NotWritten> writeTriggerFile(const std::filesystem::path& path,
                                                             const TriggerFile& trigger, whole_file::Existing existing);

std::string problemText(const FileProblem& problem);

}
