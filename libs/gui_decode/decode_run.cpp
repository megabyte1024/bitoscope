/*
 * SPDX-License-Identifier: MIT
 */

#include "decode_run.h"

#include <utility>

namespace bitoscope::gui_decode {

DecodeRun::DecodeRun(std::uint64_t id, LetGo letGo, std::vector<bool> readsGrowingCapture)
    : id_(id), letGo_(std::move(letGo)), readsGrowingCapture_(std::move(readsGrowingCapture)) {}

DecodeRun::~DecodeRun() { letGo(); }

DecodeRun::DecodeRun(DecodeRun&& other) noexcept
    : id_(std::exchange(other.id_, 0)),
      letGo_(std::exchange(other.letGo_, nullptr)),
      readsGrowingCapture_(std::exchange(other.readsGrowingCapture_, {})) {}

DecodeRun& DecodeRun::operator=(DecodeRun&& other) noexcept {
  if (this == &other) return *this;
  letGo();
  id_ = std::exchange(other.id_, 0);
  letGo_ = std::exchange(other.letGo_, nullptr);
  readsGrowingCapture_ = std::exchange(other.readsGrowingCapture_, {});
  return *this;
}

bool DecodeRun::readsGrowingCapture(std::size_t position) const {
  return position < readsGrowingCapture_.size() && readsGrowingCapture_[position];
}

void DecodeRun::letGo() {
  if (id_ != 0 && letGo_) letGo_(id_);
}

}
