/*
 * SPDX-License-Identifier: MIT
 */

#include "next_shown.h"

#include <utility>

#include "decoder_chain_config.h"

namespace bitoscope::gui_decode {

void CaptureLanes::letGo() {
  decodes.cancel();
  annotations.captureLetGo();
}

bool CaptureLanes::decoderChecked(std::uint64_t run, std::size_t position, const std::optional<std::string>& refusal,
                                  std::span<DecoderConfig> configs,
                                  const bitoscope::decode::DecoderRegistry& registry) {
  if (run == 0 || run != annotations.run()) return false;
  const std::optional<std::size_t> decoder = annotations.decoderAt(position);
  if (!decoder) return false;
  bool decodeAgain = false;
  for (const std::size_t refused : decoderAnswered(configs, *decoder, refusal, registry)) {
    const std::optional<std::size_t> at = annotations.runPositionOf(refused);
    if (!at) continue;
    annotations.clear(refused);
    decodeAgain = decodes.refused(run, *at) || decodeAgain;
  }
  return decodeAgain;
}

void NextShown::request(std::uint64_t capture) { waiting_ = capture; }

std::optional<std::uint64_t> NextShown::takeStart() {
  if (decoding_ || !waiting_) return std::nullopt;
  decoding_ = std::exchange(waiting_, std::nullopt);
  return decoding_;
}

std::optional<NextShown::Change> NextShown::takeReady() {
  if (!decoding_ || lanes_.annotations.anyDecoding()) return std::nullopt;
  return takeDecoding();
}

std::optional<NextShown::Change> NextShown::takeNewest() {
  if (waiting_) {
    Change change;
    change.capture = *waiting_;
    drop();
    return change;
  }
  if (!decoding_) return std::nullopt;
  return takeDecoding();
}

NextShown::Change NextShown::takeDecoding() {
  constexpr bool decodeStarted = true;
  const std::uint64_t capture = *std::exchange(decoding_, std::nullopt);
  return Change{capture, std::exchange(lanes_, CaptureLanes{}), decodeStarted};
}

void NextShown::drop() {
  lanes_.letGo();
  decoding_.reset();
  waiting_.reset();
}

void NextShown::keepOnly(const bitoscope::gui_capture::CaptureHistory& list) {
  if (waiting_ && list.find(*waiting_) == nullptr) waiting_.reset();
  if (decoding_ && list.find(*decoding_) == nullptr) {
    lanes_.letGo();
    decoding_.reset();
  }
}

}
