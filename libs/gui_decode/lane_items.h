/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <vector>

#include "decoded_annotations.h"
#include "row_search.h"

namespace bitoscope::gui_decode {

class LaneItems final : public trigger_row::StoredItems {
 public:
  LaneItems(const std::shared_ptr<const DecodedAnnotations>& annotations, std::vector<uint32_t> rows);

  std::expected<trigger_items::SourceNews, std::string> itemsEndingIn(uint64_t firstSample,
                                                                      uint64_t samples) const override;
  bool gone() const override { return annotations_.expired(); }

 private:
  std::weak_ptr<const DecodedAnnotations> annotations_;
  std::vector<uint32_t> rows_;
};

}
