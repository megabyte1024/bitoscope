/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include "annotation_budget.h"
#include "stream.h"

namespace bitoscope::decode {

class HeldItems {
 public:
  bool add(std::span<const StreamItem> batch, AnnotationMemory& memory);
  void freeInto(AnnotationMemory& memory);

  std::size_t size() const { return size_; }

 private:
  friend class HeldItemsInput;

  std::vector<std::vector<StreamItem>> blocks_;
  std::size_t size_ = 0;
  std::size_t charged_ = 0;
};

class HeldItemsInput final : public StreamInput {
 public:
  explicit HeldItemsInput(const HeldItems& items) : items_(items) {}
  std::optional<StreamItem> next() override;

 private:
  const HeldItems& items_;
  std::size_t block_ = 0;
  std::size_t at_ = 0;
};

}
