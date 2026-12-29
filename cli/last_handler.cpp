/*
 * SPDX-License-Identifier: MIT
 */

#include "last_handler.h"

#include <new>

#include "cli_exit_codes.h"

namespace bitoscope::cli {

int runWithLastHandler(const std::function<int()>& run, std::FILE* err) noexcept {
  const char* text = nullptr;
  try {
    return run();
  } catch (const std::bad_alloc&) {
    text = "bitoscope_cli: not enough memory to go on, program ends\n";
  } catch (...) {
    text = "bitoscope_cli: unexpected error, program ends\n";
  }
  (void)std::fputs(text, err);
  (void)std::fflush(err);
  return kExitFailed;
}

}
