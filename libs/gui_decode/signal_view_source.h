/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <expected>
#include <functional>
#include <memory>
#include <string>

#include "decoder.h"

namespace bitoscope::gui_decode {

using SignalViewSource =
  std::function<std::expected<std::shared_ptr<const bitoscope::decode::SignalView>, std::string>()>;

}
