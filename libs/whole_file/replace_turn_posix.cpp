/*
 * SPDX-License-Identifier: MIT
 */

#include "replace_turn.h"

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <thread>
#include <utility>

namespace bitoscope::whole_file {

std::expected<ReplaceTurn, std::error_code> ReplaceTurn::waitFor(const std::filesystem::path& file) {
  constexpr std::chrono::seconds longestWait{5};
  constexpr std::chrono::milliseconds pause{2};
  const std::filesystem::path folder = file.has_parent_path() ? file.parent_path() : std::filesystem::path(".");
  const int handle = ::open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (handle < 0) return std::unexpected(std::error_code(errno, std::generic_category()));
  ReplaceTurn turn(handle);
  const auto end = std::chrono::steady_clock::now() + longestWait;
  while (::flock(handle, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK) {
    if (std::chrono::steady_clock::now() >= end) return std::unexpected(std::make_error_code(std::errc::text_file_busy));
    std::this_thread::sleep_for(pause);
  }
  return turn;
}

ReplaceTurn::ReplaceTurn(ReplaceTurn&& other) noexcept : handle_(std::exchange(other.handle_, kNone)) {}

ReplaceTurn::~ReplaceTurn() {
  if (handle_ != kNone) ::close(static_cast<int>(handle_));
}

}
