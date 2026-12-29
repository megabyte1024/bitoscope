/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdio>
#include <functional>

namespace bitoscope::cli {

int runWithLastHandler(const std::function<int()>& run, std::FILE* err) noexcept;

}
