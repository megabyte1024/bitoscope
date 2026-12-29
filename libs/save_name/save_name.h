/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace bitoscope::save_name {

bool hasFileExtension(std::string_view fileName);

std::string_view nameWithoutExtension(std::string_view fileName);

std::string withExtension(std::string_view path, std::string_view extension);

std::string fileSafeName(std::string_view name);

std::string numberedFileName(std::string_view chosenName, std::uint64_t number);

std::uint64_t highestFileNumber(std::string_view chosenName, std::span<const std::string> fileNames);

struct NumberedFile {
  std::filesystem::path path;
  std::uint64_t number = 0;
};
std::expected<NumberedFile, std::string> nextNumberedFile(const std::filesystem::path& chosen, std::uint64_t lastUsed);

std::expected<std::filesystem::path, std::string> makeNewFolder(const std::filesystem::path& wanted);

}
