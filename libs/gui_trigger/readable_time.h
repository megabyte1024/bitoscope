/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

#include "duration.h"

namespace bitoscope::gui_trigger {

trigger_row::Duration readableAtLeast(uint64_t samples, uint64_t rateMilliHz);

trigger_row::Duration readableAtMost(uint64_t samples, uint64_t rateMilliHz);

}
