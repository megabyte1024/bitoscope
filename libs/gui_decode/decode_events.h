/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace bitoscope::gui_decode {

class DecodedAnnotations;
struct DecodeProgress;
struct DecoderCatalog;

struct DecodeEvents {
  using Result = std::expected<std::shared_ptr<const DecodedAnnotations>, std::string>;

  std::function<void(const std::shared_ptr<const DecoderCatalog>& catalog)> onDecodersReady;
  std::function<void(std::uint64_t run, std::size_t decoderIndex, const std::optional<std::string>& refusal)>
      onDecoderChecked;
  std::function<void(std::uint64_t run, std::size_t decoderIndex, const DecodeProgress& progress)> onDecoderProgress;
  std::function<void(std::uint64_t run, std::size_t decoderIndex)> onDecoderOverBudget;
  std::function<void(std::uint64_t run, std::size_t decoderIndex, const Result& result)> onDecoderResult;
  std::function<void(std::uint64_t run)> onDecodeRunEnded;
  std::function<void()> onDecodersEnded;
};

}
