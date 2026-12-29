/*
 * SPDX-License-Identifier: MIT
 */

#include "program_config.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <fstream>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>

#include "numbers_as_text.h"
#include "path_text.h"
#include "whole_file.h"

namespace bitoscope::program_config {

namespace {

constexpr std::string_view kDecoderMemoryLimit = "decoder_memory_limit_mib";

constexpr std::string_view kDefaultFile =
    "# Settings of bitoscope that its window does not show. bitoscope and bitoscope_cli read them when they start.\n"
    "# Each line is 'name = value'; text after # is comment.\n"
    "\n"
    "# Most memory that one decoder program may take, in MiB (64 to 1'048'576). Decoder that needs more fails with\n"
    "# message; capture and other decoders stay.\n"
    "decoder_memory_limit_mib = 1024\n";

std::string_view trimmed(std::string_view text) {
  constexpr std::string_view kSpace = " \t\r";
  const auto first = text.find_first_not_of(kSpace);
  if (first == std::string_view::npos) return {};
  return text.substr(first, text.find_last_not_of(kSpace) - first + 1);
}

std::optional<uint64_t> wholeNumber(std::string_view text) {
  std::string digits;
  const std::size_t first_group = text.find('\'');
  if (first_group == std::string_view::npos) {
    digits = text;
  } else {
    if (first_group == 0 || first_group > 3 || text.size() % 4 != first_group) return std::nullopt;
    for (std::size_t at = 0; at < text.size(); ++at) {
      if ((text[at] == '\'') != (at % 4 == first_group)) return std::nullopt;
      if (text[at] != '\'') digits += text[at];
    }
  }
  uint64_t value = 0;
  const auto read = std::from_chars(digits.data(), digits.data() + digits.size(), value);
  if (digits.empty() || read.ec != std::errc() || read.ptr != digits.data() + digits.size()) return std::nullopt;
  return value;
}

}

std::filesystem::path configFile(const std::filesystem::path& settings_directory) {
  return settings_directory / "bitoscope.conf";
}

ProgramConfig readProgramConfig(const std::filesystem::path& settings_directory) {
  ProgramConfig config;
  const std::filesystem::path file = configFile(settings_directory);
  std::error_code error;
  if (settings_directory.empty() || !std::filesystem::exists(file, error)) return config;
  std::ifstream in(file, std::ios::binary);
  std::size_t number = 0;
  for (std::string line; std::getline(in, line);) {
    ++number;
    std::string_view text = line;
    if (number == 1 && text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    text = trimmed(text.substr(0, text.find('#')));
    if (text.empty()) continue;
    const auto problem = [&](std::string_view what) {
      config.problems.push_back(std::format("{}, line {}: {}", display_text::pathText(file), number, what));
    };
    const std::size_t equals = text.find('=');
    if (equals == std::string_view::npos) {
      problem(std::format("'{}' is not 'name = value'", text));
      continue;
    }
    const std::string_view name = trimmed(text.substr(0, equals));
    const std::string_view value = trimmed(text.substr(equals + 1));
    if (name != kDecoderMemoryLimit) {
      problem(std::format("there is no setting '{}'", name));
      continue;
    }
    const std::optional<uint64_t> mib = wholeNumber(value);
    if (mib && *mib >= kLeastDecoderMemoryLimitMib && *mib <= kMostDecoderMemoryLimitMib) {
      config.decoder_memory_limit_mib = *mib;
      continue;
    }
    config.decoder_memory_limit_mib = kDefaultDecoderMemoryLimitMib;
    problem(std::format("{} is '{}', but must be whole number of MiB from {} to {}, without comma and unit: {} is used", name,
                        value, display_text::withThousands(kLeastDecoderMemoryLimitMib),
                        display_text::withThousands(kMostDecoderMemoryLimitMib),
                        display_text::withThousands(kDefaultDecoderMemoryLimitMib)));
  }
  if (!in.eof()) {
    config = ProgramConfig{};
    config.problems.push_back(
        std::format("{} cannot be read: its default values are used", display_text::pathText(file)));
  }
  return config;
}

std::expected<void, std::string> writeMissingProgramConfig(const std::filesystem::path& settings_directory) {
  if (settings_directory.empty()) return {};
  const std::filesystem::path target = configFile(settings_directory);
  std::error_code error;
  if (std::filesystem::exists(target, error)) return {};
  auto file = whole_file::WholeFile::inMadeFolder(target);
  if (!file) return std::unexpected(std::move(file.error()));
  if (auto written = file->write(kDefaultFile); !written) return written;
  auto finished = file->finish(whole_file::Existing::Keep);
  const bool otherWindowWroteIt = !finished && std::filesystem::exists(target, error);
  if (finished || otherWindowWroteIt) return {};
  return std::unexpected(std::move(finished.error().why));
}

}
