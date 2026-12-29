/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

#include "capture_extent.h"
#include "decoder.h"
#include "decoder_chain.h"
#include "loaded_items.h"
#include "raw_capture_buffer.h"

namespace bitoscope::decoder_host {

struct StoredDecode {
  const capture::RawCaptureBuffer& buffer;
  capture::CaptureExtent extent;
  std::span<const uint32_t> rows;
  uint64_t mostBytes = UINT64_MAX;
  std::stop_token stop{};
  std::function<void(uint64_t samplesDone)> progress{};
};

std::expected<void, std::string> checkStored(std::span<const decode::ChainInstance> stack,
                                             const decode::CaptureFacts& facts);

std::expected<trigger_items::LoadedItems, std::string> decodeStored(std::span<decode::ChainInstance> stack,
                                                                    const StoredDecode& request);

}
