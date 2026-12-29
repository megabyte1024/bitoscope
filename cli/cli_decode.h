/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <ostream>
#include <span>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

#include "capture_extent.h"
#include "cli_annotation_filter.h"
#include "cli_args.h"
#include "decoder_chain.h"
#include "decoder_registry.h"
#include "raw_buffer_signal_view.h"
#include "raw_capture_buffer.h"

namespace bitoscope::cli {

using ConfiguredDecoder = bitoscope::decode::ChainInstance;

std::expected<std::vector<ConfiguredDecoder>, std::string> validateDecoders(
    const CliOptions& opts, const bitoscope::decode::DecoderRegistry& registry, uint32_t samples_per_window);

struct DecodeOptions {
  bitoscope::capture::ExtentTail tail = bitoscope::capture::ExtentTail::Exact;
  std::stop_token stop{};
  uint64_t most_result_bytes = std::numeric_limits<uint64_t>::max();
  const AnnotationFilter* filter = nullptr;
  std::function<void(uint64_t stored)> before_store_for_test{};
  std::function<void(std::size_t decoder, const decode::Annotation& annotation, std::span<const uint8_t> bytes)>
      each_result_for_test{};
};

std::expected<void, std::string> runDecoders(std::span<ConfiguredDecoder> decoders,
                                             const bitoscope::capture::RawCaptureBuffer& buffer,
                                             bitoscope::capture::CaptureExtent extent, std::ostream& out,
                                             const DecodeOptions& options = {});

std::vector<std::pair<std::string, std::string>> decoderSetup(std::span<const ConfiguredDecoder> decoders);

}
