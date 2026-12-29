/*
 * SPDX-License-Identifier: MIT
 */

#include "trigger_json.h"

#include <format>
#include <fstream>
#include <new>

#include "path_text.h"
#include "trigger_reader.h"
#include "whole_file.h"

namespace bitoscope::trigger_file {

namespace {

std::unexpected<std::string> fileRefused(const std::filesystem::path& path, std::string_view what) {
  return std::unexpected(std::format("{}: {}", display_text::pathText(path), what));
}

std::expected<TriggerFile, FileProblem> readText(std::string_view json, Reading reading) {
  try {
    if (json.size() > kMostFileBytes) {
      return std::unexpected(FileProblem{std::nullopt, "trigger is larger than 1 MiB"});
    }
    return readTrigger(json, reading);
  } catch (const std::bad_alloc&) {
    return std::unexpected(FileProblem{std::nullopt, "not enough memory to read trigger"});
  }
}

}

std::expected<TriggerFile, FileProblem> parseTrigger(std::string_view json) { return readText(json, Reading::File); }

std::expected<TriggerFile, FileProblem> parseDraftTrigger(std::string_view json) {
  return readText(json, Reading::Draft);
}

std::expected<TriggerFile, std::string> readTriggerFile(const std::filesystem::path& path) {
  try {
    std::ifstream in(path, std::ios::binary);
    if (!in) return fileRefused(path, "could not be opened");
    std::string json(kMostFileBytes + 1, '\0');
    in.read(json.data(), static_cast<std::streamsize>(json.size()));
    if (in.bad()) return fileRefused(path, "could not be read");
    json.resize(static_cast<size_t>(in.gcount()));
    auto parsed = parseTrigger(json);
    if (!parsed) return fileRefused(path, problemText(parsed.error()));
    return std::move(*parsed);
  } catch (const std::bad_alloc&) {
    return fileRefused(path, "not enough memory to read trigger");
  }
}

std::expected<void, whole_file::NotWritten> writeTriggerFile(const std::filesystem::path& path,
                                                             const TriggerFile& trigger, whole_file::Existing existing) {
  try {
    return whole_file::writeWholeFile(path, writeTrigger(trigger), existing);
  } catch (const std::bad_alloc&) {
    return fileRefused(path, "not enough memory to write trigger");
  }
}

std::string problemText(const FileProblem& problem) {
  return problem.step ? std::format("step {}: {}", *problem.step + 1, problem.text) : problem.text;
}

}
