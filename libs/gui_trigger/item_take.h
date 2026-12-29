/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

#include "decoder.h"
#include "row_spec.h"
#include "vocabulary.h"

namespace bitoscope::gui_trigger {

struct PickedItems {
  trigger_row::RowSpec shown;
  trigger_row::DecoderId decoder = 0;
  uint32_t row = 0;
  std::vector<decode::Annotation> items;
};

std::expected<trigger_row::RowSpec, std::string> triggerOnItems(const PickedItems& picked,
                                                                const trigger_items::Vocabulary& vocabulary);

}
