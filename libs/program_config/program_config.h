/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <vector>

namespace bitoscope::program_config {

inline constexpr uint64_t kDefaultDecoderMemoryLimitMib = 1024;
inline constexpr uint64_t kLeastDecoderMemoryLimitMib = 64;
inline constexpr uint64_t kMostDecoderMemoryLimitMib = 1024 * 1024;

struct ProgramConfig {
  uint64_t decoder_memory_limit_mib = kDefaultDecoderMemoryLimitMib;
  std::vector<std::string> problems;
};

std::filesystem::path configFile(const std::filesystem::path& settings_directory);

ProgramConfig readProgramConfig(const std::filesystem::path& settings_directory);

std::expected<void, std::string> writeMissingProgramConfig(const std::filesystem::path& settings_directory);

}
