/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <functional>
#include <thread>

#include "unique_fd.h"

namespace bitoscope::gui::linux_platform {

bool hasHungUp(int connection);

class HangUpWatch {
 public:
  using EndIfAllowed = std::function<bool()>;

  HangUpWatch(int connection, std::chrono::milliseconds limit, EndIfAllowed notReleasedInTime);
  ~HangUpWatch();
  HangUpWatch(const HangUpWatch&) = delete;
  HangUpWatch& operator=(const HangUpWatch&) = delete;

 private:
  void watch() const;

  const int connection_;
  const std::chrono::milliseconds limit_;
  const EndIfAllowed notReleasedInTime_;
  const UniqueFd released_;
  std::thread thread_;
};

}
