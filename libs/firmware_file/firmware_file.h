/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <vector>

namespace bitoscope::firmware_file {

inline constexpr uint64_t kMostBytes = 64ull * 1024 * 1024;

std::expected<std::vector<uint8_t>, std::string> readFirmwareFile(const std::filesystem::path& file);

}
