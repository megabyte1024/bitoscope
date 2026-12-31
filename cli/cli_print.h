/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <ostream>
#include <string_view>

#include "cli_args.h"
#include "run_stop.h"

namespace bitoscope::cli {

void printLine(std::ostream& stream, std::string_view line);

int interruptedBeforeStart(const CliOptions& opts, const RunStop& stop, std::ostream& err);

}
