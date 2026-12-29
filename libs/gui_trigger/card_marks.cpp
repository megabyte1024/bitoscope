/*
 * SPDX-License-Identifier: MIT
 */

#include "card_marks.h"

#include <algorithm>

namespace bitoscope::gui_trigger {

void CardMarks::toggleMore(size_t step) {
  if (step >= moreOpen_.size()) moreOpen_.resize(step + 1);
  moreOpen_[step] = !moreOpen_[step];
}

bool CardMarks::takeShow(size_t step) {
  if (toShow_ != step) return false;
  toShow_.reset();
  return true;
}

void CardMarks::show(size_t step) {
  selected_ = step;
  toShow_ = step;
}

void CardMarks::added(size_t step) { show(step); }

void CardMarks::moved(size_t from, size_t to) {
  moreOpen_.resize((std::max)({moreOpen_.size(), from + 1, to + 1}));
  const bool open = moreOpen_[from];
  moreOpen_.erase(moreOpen_.begin() + static_cast<std::ptrdiff_t>(from));
  moreOpen_.insert(moreOpen_.begin() + static_cast<std::ptrdiff_t>(to), open);
  selected_ = to;
  toShow_ = to;
}

void CardMarks::removed(size_t step, size_t stepsLeft) {
  if (step < moreOpen_.size()) moreOpen_.erase(moreOpen_.begin() + static_cast<std::ptrdiff_t>(step));
  toShow_.reset();
  selected_.reset();
  if (stepsLeft > 0) selected_ = (std::min)(step, stepsLeft - 1);
}

void CardMarks::restored(std::optional<size_t> step) {
  selected_ = step;
  toShow_ = step;
}

}
