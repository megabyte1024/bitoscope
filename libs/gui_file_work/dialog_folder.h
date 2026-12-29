/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <filesystem>
#include <optional>

namespace bitoscope::gui_file_work {

inline constexpr std::chrono::milliseconds kLongestWaitForFolder{3000};

std::optional<std::filesystem::path> dialogFolder(const std::optional<std::filesystem::path>& answered,
                                                  std::chrono::milliseconds waited);

}
