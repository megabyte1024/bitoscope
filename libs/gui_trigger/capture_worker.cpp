/*
 * SPDX-License-Identifier: MIT
 */

#include "capture_worker.h"

#include <atomic>

namespace bitoscope::gui_trigger {

uint64_t nextCaptureWorkNumber() {
  static std::atomic<uint64_t> last{0};
  return ++last;
}

}
