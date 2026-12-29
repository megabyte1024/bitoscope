/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <filesystem>
#include <memory>
#include <shared_mutex>

namespace bitoscope::hdf5 {

std::shared_ptr<std::shared_mutex> turnsAtFile(const std::filesystem::path& path);

}
