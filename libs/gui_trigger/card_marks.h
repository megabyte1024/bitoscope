/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <optional>
#include <vector>

namespace bitoscope::gui_trigger {

class CardMarks {
 public:
  std::optional<size_t> selected() const { return selected_; }
  void select(size_t step) { selected_ = step; }

  bool moreIsOpen(size_t step) const { return step < moreOpen_.size() && moreOpen_[step]; }
  void toggleMore(size_t step);

  bool takeShow(size_t step);

  void show(size_t step);
  void added(size_t step);
  void moved(size_t from, size_t to);
  void removed(size_t step, size_t stepsLeft);
  void restored(std::optional<size_t> step);

 private:
  std::optional<size_t> selected_;
  std::optional<size_t> toShow_;
  std::vector<bool> moreOpen_;
};

}
