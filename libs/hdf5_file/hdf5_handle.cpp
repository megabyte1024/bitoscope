/*
 * SPDX-License-Identifier: MIT
 */

#include "hdf5_handle.h"

#include <mutex>
#include <utility>

#include "hdf5_lock.h"

namespace bitoscope::hdf5 {

Handle::Handle(Handle&& other) noexcept : id_(std::exchange(other.id_, H5I_INVALID_HID)), closer_(other.closer_) {}

Handle& Handle::operator=(Handle&& other) noexcept {
  if (this != &other) {
    close();
    id_ = std::exchange(other.id_, H5I_INVALID_HID);
    closer_ = other.closer_;
  }
  return *this;
}

Handle::~Handle() { close(); }

bool Handle::close() {
  const hid_t id = std::exchange(id_, H5I_INVALID_HID);
  if (id < 0) return true;
  const std::lock_guard lock(libraryMutex());
  return closer_(id) >= 0;
}

}
