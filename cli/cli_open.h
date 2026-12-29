/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <functional>
#include <ostream>

#include "cli_args.h"
#include "cli_trigger_file.h"
#include "run_stop.h"

namespace bitoscope::cli {

struct OpenSeams {
  std::ostream& out;
  std::ostream& err;
  RunStop& stop;
  DecoderSource decoders{};
  std::function<uint64_t()> most_result_bytes{};
};

int runOpen(const CliOptions& opts, const OpenSeams& seams);

}
