/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

#include "annotation_store.h"
#include "capture_history.h"
#include "decoder_config.h"
#include "decoder_registry.h"
#include "panel_decodes.h"

namespace bitoscope::gui_decode {

struct CaptureLanes {
  AnnotationStore annotations;
  PanelDecodes decodes;

  void letGo();
  bool decoderChecked(std::uint64_t run, std::size_t position, const std::optional<std::string>& refusal,
                      std::span<DecoderConfig> configs, const bitoscope::decode::DecoderRegistry& registry);
};

class NextShown {
 public:
  struct Change {
    std::uint64_t capture = 0;
    CaptureLanes lanes;
    bool decodeStarted = false;
  };

  void request(std::uint64_t capture);
  std::optional<std::uint64_t> takeStart();
  std::optional<std::uint64_t> decoding() const { return decoding_; }
  bool pending() const { return decoding_ || waiting_; }
  CaptureLanes& lanes() { return lanes_; }

  std::optional<Change> takeReady();
  std::optional<Change> takeNewest();
  void drop();
  void keepOnly(const bitoscope::gui_capture::CaptureHistory& list);

 private:
  Change takeDecoding();

  std::optional<std::uint64_t> decoding_;
  std::optional<std::uint64_t> waiting_;
  CaptureLanes lanes_;
};

}
