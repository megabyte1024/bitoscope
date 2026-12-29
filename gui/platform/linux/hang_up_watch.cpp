/*
 * SPDX-License-Identifier: MIT
 */

#include "hang_up_watch.h"

#include <poll.h>
#include <sys/eventfd.h>

#include <array>
#include <cerrno>
#include <cstdint>
#include <span>
#include <system_error>
#include <utility>

namespace bitoscope::gui::linux_platform {

namespace {

constexpr std::chrono::milliseconds kWithoutLimit{-1};
constexpr short kHangUpOnly = 0;

int pollUntil(std::span<pollfd> connections, std::chrono::milliseconds limit) {
  int ready = 0;
  do {
    ready = poll(connections.data(), connections.size(), static_cast<int>(limit.count()));
  } while (ready < 0 && errno == EINTR);
  return ready;
}

}

bool hasHungUp(int connection) {
  pollfd one{connection, kHangUpOnly, 0};
  return connection >= 0 && pollUntil(std::span(&one, 1), std::chrono::milliseconds(0)) > 0;
}

HangUpWatch::HangUpWatch(int connection, std::chrono::milliseconds limit, EndIfAllowed notReleasedInTime)
    : connection_(connection),
      limit_(limit),
      notReleasedInTime_(std::move(notReleasedInTime)),
      released_(eventfd(0, EFD_CLOEXEC)) {
  if (connection_ < 0 || released_.get() < 0) return;
  try {
    thread_ = std::thread([this] { watch(); });
  } catch (const std::system_error&) {
  }
}

HangUpWatch::~HangUpWatch() {
  if (!thread_.joinable()) return;
  (void)eventfd_write(released_.get(), 1);
  thread_.join();
}

void HangUpWatch::watch() const {
  std::array<pollfd, 2> both{{{released_.get(), POLLIN, 0}, {connection_, kHangUpOnly, 0}}};
  if (pollUntil(both, kWithoutLimit) <= 0 || both[0].revents != 0) return;
  while (pollUntil(std::span(both).first(1), limit_) == 0) {
    if (notReleasedInTime_()) return;
  }
}

}
