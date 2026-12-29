/*
 * SPDX-License-Identifier: MIT
 */

#include "file_turns.h"

#include <map>
#include <mutex>
#include <system_error>

namespace bitoscope::hdf5 {

namespace {

std::filesystem::path askedOfDisk(const std::filesystem::path& path) {
  std::error_code error;
  std::filesystem::path file = std::filesystem::weakly_canonical(path, error);
  return error ? path : file;
}

std::shared_ptr<std::shared_mutex> turnsOfFile(const std::filesystem::path& file) {
  static std::mutex mutex;
  static std::map<std::filesystem::path, std::weak_ptr<std::shared_mutex>> turnsOfFiles;
  const std::lock_guard lock(mutex);
  std::erase_if(turnsOfFiles, [](const auto& known) { return known.second.expired(); });
  std::weak_ptr<std::shared_mutex>& known = turnsOfFiles[file];
  auto turns = known.lock();
  if (!turns) {
    turns = std::make_shared<std::shared_mutex>();
    known = turns;
  }
  return turns;
}

}

std::shared_ptr<std::shared_mutex> turnsAtFile(const std::filesystem::path& path) {
  return turnsOfFile(askedOfDisk(path));
}

}
