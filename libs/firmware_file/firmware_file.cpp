/*
 * SPDX-License-Identifier: MIT
 */

#include "firmware_file.h"

#include <cstddef>
#include <format>
#include <system_error>

#include "numbers_as_text.h"
#include "whole_file.h"

namespace bitoscope::firmware_file {

namespace {

std::unexpected<std::string> notRead(const std::error_code& error) {
  return std::unexpected(std::format("cannot be read: {}", whole_file::reasonText(error)));
}

bool isPipeOrDeviceOrFolder(const std::filesystem::path& file) {
  std::error_code ignored;
  const std::filesystem::file_status status = std::filesystem::status(file, ignored);
  return std::filesystem::exists(status) && !std::filesystem::is_regular_file(status);
}

}

std::expected<std::vector<uint8_t>, std::string> readFirmwareFile(const std::filesystem::path& file) {
  if (isPipeOrDeviceOrFolder(file)) return std::unexpected("is not regular file");
  const auto opened = whole_file::DiskFile::open(file, whole_file::DiskFile::Use::Read);
  if (!opened) return notRead(opened.error());
  const auto size = opened->size();
  if (!size) return notRead(size.error());
  if (*size == 0) return std::unexpected("is empty");
  if (*size > kMostBytes) {
    return std::unexpected(std::format("has {} bytes; firmware file has at most {}", display_text::withThousands(*size),
                                       display_text::withThousands(kMostBytes)));
  }
  std::vector<uint8_t> bytes(static_cast<size_t>(*size));
  const auto got = opened->readAt(0, bytes);
  if (!got) return notRead(got.error());
  if (*got != bytes.size()) return std::unexpected("changed while it was read");
  return bytes;
}

}
