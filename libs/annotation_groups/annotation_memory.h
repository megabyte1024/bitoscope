/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>

#include "annotation_budget.h"

namespace bitoscope::annotation_groups {

using decode::AnnotationBudget;
using decode::AnnotationMemory;

struct MemoryCharge {
  AnnotationMemory* memory = nullptr;
  std::size_t charged = 0;
  void acquire(std::size_t bytes);
  void release(std::size_t bytes);
};

struct GroupsRefusal {
  enum class Reason { OverBudget, OutOfMemory };
  Reason reason = Reason::OverBudget;
  std::size_t stored = 0;
  bool operator==(const GroupsRefusal&) const = default;
};

}
