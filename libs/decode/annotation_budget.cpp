/*
 * SPDX-License-Identifier: MIT
 */

#include "annotation_budget.h"

namespace bitoscope::decode {

AnnotationBudget::AnnotationBudget(std::uint64_t limitBytes, std::uint64_t heldBytes)
    : limit_(limitBytes), held_(heldBytes) {}

bool AnnotationBudget::acquire(std::size_t bytes) {
  if (held_ > limit_ || bytes > limit_ - held_) return false;
  held_ += bytes;
  return true;
}

void AnnotationBudget::release(std::size_t bytes) { held_ -= bytes; }

ReservedMemory::ReservedMemory(AnnotationMemory* memory, std::uint64_t bytes)
    : memory_(memory),
      bytes_(static_cast<std::size_t>(bytes)),
      granted_(memory == nullptr || memory->acquire(bytes_)) {}

ReservedMemory::~ReservedMemory() {
  if (memory_ != nullptr && granted_) memory_->release(bytes_);
}

}
