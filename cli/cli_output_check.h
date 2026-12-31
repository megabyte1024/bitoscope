/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <system_error>

#include "cli_args.h"
#include "path_text.h"
#include "typed_path.h"

namespace bitoscope::cli {

namespace output_detail {

inline bool isThereEvenAsDanglingSymlink(const std::filesystem::path& p) {
  std::error_code ec;
  const auto status = std::filesystem::symlink_status(p, ec);
  if (status.type() == std::filesystem::file_type::not_found) return false;
  return true;
}

}

inline std::expected<void, std::string> checkOutputTarget(const CliOptions& opts) {
  namespace fs = std::filesystem;
  if (opts.output_file.empty()) return {};

  const fs::path target = typed_text::pathOf(opts.output_file);
  const std::string shown = std::format("'{}'", opts.output_file);
  std::error_code ec;

  if (output_detail::isThereEvenAsDanglingSymlink(target)) {
    return std::unexpected(std::format("output file {} already exists (or cannot be inspected); there is no "
                                       "overwrite, remove it or choose another name", shown));
  }

  fs::path dir = target.parent_path();
  if (dir.empty()) dir = ".";
  if (!fs::is_directory(dir, ec)) {
    return std::unexpected(std::format("output directory '{}' does not exist or is not directory",
                                       display_text::pathText(dir)));
  }

  fs::path probe = target;
  probe += ".probe";
  if (output_detail::isThereEvenAsDanglingSymlink(probe)) {
    return std::unexpected(std::format("probe file '{}' already exists; remove it first",
                                       display_text::pathText(probe)));
  }
  {
    std::ofstream file(probe, std::ios::binary);
    if (!file) {
      return std::unexpected(std::format("cannot create files in output directory '{}'", display_text::pathText(dir)));
    }
  }
  fs::remove(probe, ec);
  return {};
}

}
