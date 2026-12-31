/*
 * SPDX-License-Identifier: MIT
 */

#include "save_name.h"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <format>
#include <system_error>
#include <vector>

#include "path_text.h"
#include "typed_path.h"

namespace bitoscope::save_name {

using typed_text::pathOf;
using display_text::pathText;

namespace {

bool isAsciiLetter(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool isAsciiDigit(char c) {
  return c >= '0' && c <= '9';
}

constexpr std::size_t kNumberDigits = 4;

char lowerAscii(char c) {
  return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

bool sameName(std::string_view a, std::string_view b) {
  return std::ranges::equal(a, b, {}, lowerAscii, lowerAscii);
}

}

bool hasFileExtension(std::string_view fileName) {
  const std::size_t dot = fileName.rfind('.');
  if (dot == std::string_view::npos || dot == 0 || dot + 1 == fileName.size()) {
    return false;
  }
  bool letter = false;
  for (const char c : fileName.substr(dot + 1)) {
    if (isAsciiLetter(c)) {
      letter = true;
    } else if (!isAsciiDigit(c)) {
      return false;
    }
  }
  return letter;
}

namespace {

struct NameParts {
  std::string_view stem;
  std::string_view extension;
};

NameParts splitName(std::string_view name) {
  const std::size_t dot = hasFileExtension(name) ? name.rfind('.') : name.size();
  return {name.substr(0, dot), name.substr(dot)};
}

}

std::string_view nameWithoutExtension(std::string_view fileName) {
  return splitName(fileName).stem;
}

std::string withExtension(std::string_view path, std::string_view extension) {
  const std::size_t separator = path.find_last_of("/\\");
  const std::string_view name = separator == std::string_view::npos ? path : path.substr(separator + 1);
  std::string out(path);
  if (name.empty() || hasFileExtension(name)) {
    return out;
  }
  if (!name.ends_with('.')) out += '.';
  out += extension;
  return out;
}

std::string fileSafeName(std::string_view name) {
  std::string safe;
  for (const char c : name) {
    const bool bad = static_cast<unsigned char>(c) < 0x20 || std::string_view("<>:\"/\\|?*").contains(c);
    safe += bad ? '_' : c;
  }
  return safe;
}

std::string numberedFileName(std::string_view chosenName, std::uint64_t number) {
  const auto [stem, extension] = splitName(chosenName);
  return std::format("{}_{:0{}}{}", stem, number, kNumberDigits, extension);
}

std::uint64_t highestFileNumber(std::string_view chosenName, std::span<const std::string> fileNames) {
  const auto [stem, extension] = splitName(chosenName);
  std::uint64_t highest = 0;
  for (const std::string& fileName : fileNames) {
    std::string_view rest = fileName;
    if (rest.size() < stem.size() + 1 + kNumberDigits + extension.size() || !sameName(rest.substr(0, stem.size()), stem) ||
        rest[stem.size()] != '_' || !sameName(rest.substr(rest.size() - extension.size()), extension)) {
      continue;
    }
    rest = rest.substr(stem.size() + 1, rest.size() - stem.size() - 1 - extension.size());
    std::uint64_t number = 0;
    const auto [end, error] = std::from_chars(rest.data(), rest.data() + rest.size(), number);
    if (error == std::errc() && end == rest.data() + rest.size()) {
      highest = (std::max)(highest, number);
    }
  }
  return highest;
}

std::expected<NumberedFile, std::string> nextNumberedFile(const std::filesystem::path& chosen, std::uint64_t lastUsed) {
  const std::filesystem::path folder = chosen.has_parent_path() ? chosen.parent_path() : std::filesystem::path(".");
  std::vector<std::string> names;
  std::error_code error;
  for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
    names.push_back(pathText(it->path().filename()));
  }
  if (error) {
    return std::unexpected(std::format("cannot read folder {}: {}", pathText(folder), error.message()));
  }
  const std::string name = pathText(chosen.filename());
  const std::uint64_t number = (std::max)(lastUsed, highestFileNumber(name, names)) + 1;
  const std::string next = numberedFileName(name, number);
  return NumberedFile{chosen.parent_path() / pathOf(next), number};
}

std::expected<std::filesystem::path, std::string> makeNewFolder(const std::filesystem::path& wanted) {
  constexpr int kMostTries = 1000;
  std::filesystem::path folder = wanted;
  std::error_code error;
  for (int number = 2; number <= kMostTries + 1; ++number) {
    if (std::filesystem::create_directory(folder, error)) return folder;
    std::error_code unknown;
    if (error && !std::filesystem::exists(folder, unknown)) break;
    folder = wanted.parent_path() / pathOf(std::format("{}_{}", pathText(wanted.filename()), number));
  }
  return std::unexpected(std::format("cannot make folder {}: {}", pathText(wanted),
                                     error ? error.message() : std::string("too many folders of this name")));
}
}
