/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <expected>
#include <memory>
#include <string>
#include <vector>

#include "acquisition.h"
#include "source_maker.h"

namespace bitoscope::acquisition {

class AskedDecoders {
 public:
  AskedDecoders() = default;
  ~AskedDecoders() { letGo(); }
  AskedDecoders(AskedDecoders&& other) noexcept = default;
  AskedDecoders& operator=(AskedDecoders&& other) noexcept;
  AskedDecoders(const AskedDecoders&) = delete;
  AskedDecoders& operator=(const AskedDecoders&) = delete;

  static std::expected<AskedDecoders, std::string> ask(const AcquireRequest& request, const AcquisitionSeams& seams);

  std::expected<trigger_items::SourceNeeds, std::string> waitChecked(const AcquisitionSeams& seams);
  std::expected<void, std::string> start(const AcquisitionSeams& seams);

  bool empty() const { return sources_.empty(); }
  std::vector<std::shared_ptr<trigger_items::ItemSource>> sources() const { return {sources_.begin(), sources_.end()}; }
  void letGo();

 private:
  std::vector<std::shared_ptr<trigger_items::StartableSource>> sources_;
};

}
