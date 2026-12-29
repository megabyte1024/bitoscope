/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

#include "word.h"

namespace bitoscope::trigger_row::words {

Word inOrderOf(Word events, Word marks);

Word onEvents(Word events, Word ordered);

Word whereNextIs(Word wanted, Word items);

Word whileAhead(int64_t lead, Word marks, Word others);

}
