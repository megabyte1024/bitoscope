/*
 * SPDX-License-Identifier: MIT
 */

#include "cli_print.h"

#include <format>
#include <syncstream>

#include "cli_exit_codes.h"

namespace bitoscope::cli {

void printLine(std::ostream& stream, std::string_view line) { std::osyncstream(stream) << line << '\n' << std::flush; }

int interruptedBeforeStart(const CliOptions& opts, const RunStop& stop, std::ostream& err) {
  printLine(err, std::format("bitoscope_cli: {}{}", stop.reason(),
                             opts.action == Action::Acquire ? " before capture was started; nothing was saved" : ""));
  return kExitFailed;
}

}
