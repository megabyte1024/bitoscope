/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <vector>

#include "decoder.h"
#include "item_source.h"

namespace bitoscope::trigger_items {

struct AskedRead {
  std::string input;
  size_t from = 0;
  std::string output;
  bool operator==(const AskedRead&) const = default;
};

struct AskedDecoder {
  std::string calledInTrigger;
  std::string decoder;
  decode::ChannelMap places{};
  decode::OptionMap options{};
  std::vector<uint32_t> rows{};
  std::vector<AskedRead> reads{};
};

struct SourceRequest {
  std::vector<AskedDecoder> decoders;
  uint64_t sampleRateMilliHz = 0;
  uint32_t capturedLines = 0;
  uint32_t samplesPerWindow = 0;
};

struct SourceNeeds {
  uint64_t historySamples = 0;
  uint64_t memoryBytes = 0;
};

class StartableSource : public ItemSource {
 public:
  virtual std::expected<bool, std::string> waitChecked(std::chrono::milliseconds atMost) = 0;
  virtual SourceNeeds needs() const = 0;
  virtual void start() = 0;
  virtual std::expected<bool, std::string> waitStarted(std::chrono::milliseconds atMost) = 0;
};

using Sources = std::vector<std::unique_ptr<StartableSource>>;

class SourceMaker {
 public:
  virtual ~SourceMaker() = default;

  virtual std::expected<Sources, std::string> ask(const SourceRequest& request) = 0;
  virtual std::expected<SourceNeeds, std::string> leastNeeds(const SourceRequest& request) const = 0;
};

}
