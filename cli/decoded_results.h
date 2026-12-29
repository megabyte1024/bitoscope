/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

#include "annotation_groups.h"
#include "annotation_memory.h"
#include "decoder.h"
#include "derived_row_run.h"

namespace bitoscope::cli {

class EmissionOrder {
 public:
  uint32_t trackOf(uint32_t row, uint32_t cls, uint64_t begin);
  uint32_t classOf(uint32_t row, uint32_t track) const;

 private:
  struct Track {
    uint32_t cls = 0;
    uint64_t last_begin = 0;
  };
  struct Row {
    uint32_t id = 0;
    std::vector<Track> tracks;
  };
  std::vector<Row> rows_;
};

class DecodedResults final : public decode::AnnotationSink {
 public:
  struct Hooks {
    std::function<void()> refused;
    std::function<void(uint64_t stored)> before_store;
  };
  explicit DecodedResults(annotation_groups::AnnotationMemory& memory, Hooks hooks = {});
  ~DecodedResults() override;
  DecodedResults(const DecodedResults&) = delete;
  DecodedResults& operator=(const DecodedResults&) = delete;

  void add(std::span<const decode::Annotation> batch) override;
  bool takesBytes() const override { return true; }
  void addBytes(const decode::Annotation& annotation, std::span<const uint8_t> bytes) override;

  std::expected<void, annotation_groups::GroupsRefusal> finish();

  using Put = std::function<bool(const decode::Annotation& annotation, std::span<const uint8_t> bytes)>;
  std::expected<void, std::string> eachInOrder(const decode::HostRows& rows, const Put& put,
                                               const std::stop_token& stop = {}) const;

 private:
  template <class Store>
  void store(const decode::Annotation& annotation, Store store);

  annotation_groups::AnnotationMemory& memory_;
  Hooks hooks_;
  EmissionOrder order_;
  annotation_groups::AnnotationGroupsBuilder builder_;
  uint64_t stored_ = 0;
  std::optional<annotation_groups::GroupsRefusal> refusal_;
  std::optional<annotation_groups::AnnotationGroups> groups_;
};

}
