/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <expected>
#include <string_view>

#include "trigger_json.h"

namespace bitoscope::trigger_file {

enum class Reading { File, Draft };

std::expected<TriggerFile, FileProblem> readTrigger(std::string_view json, Reading reading);

}
