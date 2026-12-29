/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>

namespace bitoscope::decode {

class AnnotationMemory {
 public:
  virtual ~AnnotationMemory() = default;
  virtual bool acquire(std::size_t bytes) = 0;
  virtual void release(std::size_t bytes) = 0;
};

class AnnotationBudget final : public AnnotationMemory {
 public:
  explicit AnnotationBudget(std::uint64_t limitBytes, std::uint64_t heldBytes = 0);
  bool acquire(std::size_t bytes) override;
  void release(std::size_t bytes) override;
  std::uint64_t limit() const { return limit_; }
  std::uint64_t held() const { return held_; }

 private:
  std::uint64_t limit_;
  std::uint64_t held_;
};

class ReservedMemory {
 public:
  ReservedMemory(AnnotationMemory* memory, std::uint64_t bytes);
  ~ReservedMemory();
  ReservedMemory(const ReservedMemory&) = delete;
  ReservedMemory& operator=(const ReservedMemory&) = delete;

  bool isGranted() const { return granted_; }

 private:
  AnnotationMemory* const memory_;
  const std::size_t bytes_;
  const bool granted_;
};

}
