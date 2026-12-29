/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <expected>
#include <memory>
#include <string>
#include <vector>

#include "decoded_source.h"
#include "decoder_plugin_pool.h"
#include "source_maker.h"

namespace bitoscope::decoder_host {

class TriggerDecoders final : public trigger_items::SourceMaker {
 public:
  explicit TriggerDecoders(std::vector<std::shared_ptr<DecoderPluginPool>> programs) : programs_(std::move(programs)) {}

  std::expected<trigger_items::Sources, std::string> ask(const trigger_items::SourceRequest& request) override;
  std::expected<trigger_items::SourceNeeds, std::string> leastNeeds(
      const trigger_items::SourceRequest& request) const override;

  size_t leaving() const { return worker_.leaving(); }

 private:
  std::vector<std::shared_ptr<DecoderPluginPool>> programs_;
  SourceWorker worker_;
};

}
