/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <vector>

#include "row_spec.h"
#include "vocabulary.h"

namespace bitoscope::trigger {

struct TriggerRequest {
  trigger_row::RowSpec row;
  uint64_t pre_trigger_samples = 0;
  uint64_t post_trigger_samples = 0;
  uint64_t timeout_s = 0;
  std::vector<trigger_items::Vocabulary> vocabularies{};
};

}
