/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "annotation_groups.h"
#include "decoder.h"

namespace bitoscope::gui_decode {

class DecodedAnnotations {
 public:
  explicit DecodedAnnotations(std::vector<bitoscope::decode::Annotation> annotations);
  explicit DecodedAnnotations(bitoscope::annotation_groups::AnnotationGroups groups);
  ~DecodedAnnotations();
  DecodedAnnotations(const DecodedAnnotations&) = delete;
  DecodedAnnotations& operator=(const DecodedAnnotations&) = delete;

  std::size_t size() const { return groups_.size(); }
  std::uint64_t memoryBytes() const { return groups_.memoryBytes(); }
  const bitoscope::annotation_groups::AnnotationGroups& groups() const { return groups_; }
  std::uint64_t serial() const { return serial_; }

 private:
  bitoscope::annotation_groups::AnnotationGroups groups_;
  std::uint64_t serial_ = 0;
};

}
