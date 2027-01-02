/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace bitoscope::decoders_lowlevel {

struct SentSerialMessage {
  uint64_t begin = 0;
  uint64_t end = 0;
  uint32_t id = 0;
  uint32_t data = 0;
  uint32_t idBits = 0;
  uint32_t dataBits = 0;
  bool crcIsRight = false;
};

class SentSerialChannel {
 public:
  explicit SentSerialChannel(bool readsShortMessages = true) : readsShortMessages_(readsShortMessages) {}
  std::optional<SentSerialMessage> add(uint64_t begin, uint64_t end, uint32_t status);
  void clear() { frames_.clear(); }
  uint64_t oldestOpen() const { return frames_.empty() ? UINT64_MAX : frames_.front().begin; }

 private:
  struct Frame {
    uint64_t begin = 0;
    bool bit2 = false;
    bool bit3 = false;
  };
  enum class Kind : uint8_t { shortMessage, enhanced };

  bool beginsLike(Kind kind) const;
  uint32_t bits(bool Frame::*line, size_t first, size_t count) const;
  SentSerialMessage shortMessage() const;
  SentSerialMessage enhancedMessage() const;

  std::vector<Frame> frames_;
  bool readsShortMessages_;
};

}
