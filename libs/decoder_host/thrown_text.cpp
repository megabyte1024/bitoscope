/*
 * SPDX-License-Identifier: MIT
 */

#include "thrown_text.h"

#include <new>
#include <system_error>

namespace bitoscope::decoder_host {

std::string thrownText(const std::exception& thrown) {
  if (dynamic_cast<const std::bad_alloc*>(&thrown) != nullptr) return "out of memory";
  if (const auto* refused = dynamic_cast<const std::system_error*>(&thrown)) return refused->code().message();
  return thrown.what();
}

}
