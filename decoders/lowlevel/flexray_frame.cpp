/*
 * SPDX-License-Identifier: MIT
 */

#include "flexray_frame.h"

#include <algorithm>
#include <format>
#include <optional>

#include "flexray_header.h"
#include "native_flexray.h"
#include "numbers_as_text.h"

namespace bitoscope::decoders_lowlevel {

namespace {

using F = NativeFlexray;

enum class Stop : uint8_t { none, cut, wrongByteStart, wrongFrameEnd };

constexpr uint64_t kHalfBitsToFirstData = 3;
constexpr uint64_t kHalfBitsToNinthBit = 18;
constexpr uint64_t kHalfBitsToNinthMiddle = 19;
constexpr uint64_t kHalfBitsToTenthMiddle = 21;
constexpr uint64_t kHalfBitsToEndOfTenthBit = 22;
constexpr uint64_t kHalfBitsToLatestTrailingFall = 23;

class FrameReader {
 public:
  FrameReader(const FlexrayBitClock& clock, const FlexraySetup& setup, const FlexrayElement& element)
      : clock_(clock), setup_(setup), edges_(element.edges), known_(element.known), closed_(element.closed) {}

  FlexrayReading read() {
    stop_ = readBytes();
    if (stop_ == Stop::none) findTrailingSequence();
    tellBits();
    tellFields();
    tellRest();
    tellItems();
    std::ranges::stable_sort(reading_.marks, {}, [](const FlexrayMark& m) { return std::tuple(m.row, m.begin, m.end, m.cls); });
    return std::move(reading_);
  }

 private:
  struct Span {
    uint64_t begin = 0;
    uint64_t end = 0;
  };

  struct TrailingSequence {
    uint64_t begin = 0;
    uint64_t end = 0;
  };

  bool isHigh(uint64_t at) const { return (std::ranges::upper_bound(edges_, at) - edges_.begin()) % 2 == 0; }

  std::optional<bool> sample(uint64_t halfBits) const {
    const uint64_t at = sync_ + clock_.samples(halfBits);
    if (at >= known_) return std::nullopt;
    return isHigh(at);
  }

  uint64_t bitsAfter(size_t byte, uint64_t bits) const { return syncs_[byte] + clock_.samples(2 * bits); }

  Stop readBytes() {
    sync_ = edges_[2];
    size_t length = kFlexrayHeaderBytes + kFlexrayCrcBytes;
    while (true) {
      syncs_.push_back(sync_);
      uint8_t byte = 0;
      for (uint32_t k = 0; k < 8; ++k) {
        const auto high = sample(kHalfBitsToFirstData + 2 * k);
        if (!high) return Stop::cut;
        byte = static_cast<uint8_t>(byte << 1 | (*high ? 1 : 0));
      }
      bytes_.push_back(byte);
      if (bytes_.size() == kFlexrayHeaderBytes) length += 2 * FlexrayHeader(bytes_).value(kFlexrayLength);
      if (bytes_.size() == length) return readFrameEnd();
      const Stop stop = findByteStart();
      if (stop != Stop::none) return stop;
    }
  }

  Stop findByteStart() {
    const auto high = sample(kHalfBitsToNinthMiddle);
    if (!high) return Stop::cut;
    if (!*high) return Stop::wrongByteStart;
    const auto fall = std::ranges::upper_bound(edges_, sync_ + clock_.samples(kHalfBitsToNinthMiddle));
    if (fall != edges_.end() && *fall <= sync_ + clock_.samples(kHalfBitsToTenthMiddle)) {
      sync_ = *fall;
      return Stop::none;
    }
    return sample(kHalfBitsToTenthMiddle).has_value() ? Stop::wrongByteStart : Stop::cut;
  }

  Stop readFrameEnd() {
    const auto first = sample(kHalfBitsToNinthMiddle);
    const auto second = sample(kHalfBitsToTenthMiddle);
    if (!first || (!*first && !second)) return Stop::cut;
    return !*first && *second ? Stop::none : Stop::wrongFrameEnd;
  }

  uint64_t frameEnd() const { return sync_ + clock_.samples(kHalfBitsToEndOfTenthBit); }

  void findTrailingSequence() {
    auto next = std::ranges::upper_bound(edges_, sync_ + clock_.samples(kHalfBitsToTenthMiddle));
    if (next == edges_.end()) return;
    if (*next > sync_ + clock_.samples(kHalfBitsToLatestTrailingFall) + 1) {
      strayFrom_ = *next;
      return;
    }
    trailing_ = TrailingSequence{*next, known_};
    if (++next == edges_.end()) return;
    trailing_->end = *next + clock_.samples(2);
    if (++next != edges_.end()) strayFrom_ = *next;
  }

  void mark(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, uint64_t value = 0, std::string text = {}) {
    end = (std::min)(end, known_);
    if (begin < end) reading_.marks.push_back({begin, end, row, cls, value, std::move(text)});
  }

  Span dataBit(size_t index) const {
    const size_t byte = index / 8;
    const size_t bit = index % 8;
    const bool beforeNextByte = bit == 7 && byte + 1 < syncs_.size();
    return {bitsAfter(byte, 1 + bit), beforeNextByte ? syncs_[byte + 1] - clock_.samples(2) : bitsAfter(byte, 2 + bit)};
  }

  void tellBits() {
    if (!setup_.showBits) return;
    const auto bit = [this](uint64_t begin, uint64_t end, uint64_t value) {
      mark(begin, end, F::kRowBits, F::kClassBit, value);
    };
    const uint64_t start = edges_[0];
    const uint64_t tss = clock_.bitsIn(edges_[1] - start);
    for (uint64_t k = 0; k < tss; ++k) {
      bit(start + clock_.samples(2 * k), k + 1 < tss ? start + clock_.samples(2 * k + 2) : edges_[1], 0);
    }
    const auto firstByteStart = [this] { return (std::max)(edges_[1], syncs_[0] - clock_.samples(2)); };
    bit(edges_[1], firstByteStart(), 1);
    for (size_t i = 0; i < bytes_.size(); ++i) {
      bit(i == 0 ? firstByteStart() : syncs_[i] - clock_.samples(2), syncs_[i], 1);
      bit(syncs_[i], bitsAfter(i, 1), 0);
      for (size_t k = 0; k < 8; ++k) {
        const Span at = dataBit(8 * i + k);
        bit(at.begin, at.end, bytes_[i] >> (7 - k) & 1u);
      }
    }
    if (stop_ != Stop::none) return;
    const size_t last = bytes_.size() - 1;
    bit(bitsAfter(last, 9), bitsAfter(last, 10), 0);
    bit(bitsAfter(last, 10), trailing_ ? trailing_->begin : frameEnd(), 1);
  }

  void field(FlexrayField at, uint32_t cls, uint64_t value) {
    if (at.first + at.count > 8 * bytes_.size()) return;
    mark(dataBit(at.first).begin, dataBit(at.first + at.count - 1).end, F::kRowFields, cls, value);
  }

  uint32_t preambleClass(const FlexrayHeader& header) const {
    const bool nothingFollows = !trailing_ && !strayFrom_ && closed_ == FlexrayClosed::byIdle;
    if (stop_ != Stop::none || header.value(kFlexrayNullIndicator) == 0) return F::kClassPreamble;
    if (trailing_ && !strayFrom_) return F::kClassMessageIdPresent;
    return nothingFollows ? F::kClassNmVectorPresent : F::kClassPreamble;
  }

  bool complete() const {
    return bytes_.size() >= kFlexrayHeaderBytes && bytes_.size() == kFlexrayHeaderBytes + payloadBytes() + kFlexrayCrcBytes;
  }

  size_t payloadBytes() const { return 2 * FlexrayHeader(bytes_).value(kFlexrayLength); }

  std::optional<uint32_t> fittingChannelClass() const {
    const auto covered = std::span(bytes_).first(bytes_.size() - kFlexrayCrcBytes);
    const uint32_t sent = flexrayFrameCrcOf(bytes_);
    if (setup_.channel != FlexrayChannel::b && sent == flexrayFrameCrc(covered, FlexrayChannel::a)) return F::kClassFrameCrcA;
    if (setup_.channel != FlexrayChannel::a && sent == flexrayFrameCrc(covered, FlexrayChannel::b)) return F::kClassFrameCrcB;
    return std::nullopt;
  }

  bool headerCrcWrong() const {
    return bytes_.size() >= kFlexrayHeaderBytes &&
           flexrayHeaderCrc(bytes_) != FlexrayHeader(bytes_).value(kFlexrayHeaderCrcField);
  }

  void tellFields() {
    mark(edges_[0], edges_[1], F::kRowFields, F::kClassTss);
    mark(edges_[1], edges_[2], F::kRowFields, F::kClassFrameStart);
    const FlexrayHeader header(bytes_);
    const auto indicator = [&](FlexrayField at, uint32_t cls, uint32_t shownWhen) {
      if (header.has(at) && header.value(at) == shownWhen) field(at, cls, 0);
    };
    const uint32_t preamble = preambleClass(header);
    indicator(kFlexrayReserved, F::kClassReservedBit, 1);
    indicator(kFlexrayPreamble, preamble, 1);
    indicator(kFlexrayNullIndicator, F::kClassNullIndicator, 0);
    indicator(kFlexraySync, F::kClassSyncIndicator, 1);
    indicator(kFlexrayStartup, F::kClassStartupIndicator, 1);
    field(kFlexrayId, F::kClassFrameId, header.value(kFlexrayId));
    field(kFlexrayLength, F::kClassPayloadLength, 2 * header.value(kFlexrayLength));
    field(kFlexrayHeaderCrcField, F::kClassHeaderCrc, header.value(kFlexrayHeaderCrcField));
    field(kFlexrayCycle, F::kClassCycle, header.value(kFlexrayCycle));
    tellPayload(preamble == F::kClassMessageIdPresent && header.value(kFlexrayPreamble) == 1);
    if (!complete()) return;
    const size_t crcAt = bytes_.size() - kFlexrayCrcBytes;
    field({8 * crcAt, 8 * kFlexrayCrcBytes}, fittingChannelClass().value_or(F::kClassFrameCrc), flexrayFrameCrcOf(bytes_));
  }

  void tellPayload(bool startsWithMessageId) {
    if (bytes_.size() < kFlexrayHeaderBytes) return;
    const size_t end = (std::min)(bytes_.size(), kFlexrayHeaderBytes + payloadBytes());
    size_t i = kFlexrayHeaderBytes;
    if (startsWithMessageId && payloadBytes() >= 2 && end >= i + 2) {
      field({8 * i, 16}, F::kClassMessageId, static_cast<uint64_t>(bytes_[i]) << 8 | bytes_[i + 1]);
      i += 2;
    }
    for (; i < end; ++i) field({8 * i, 8}, F::kClassData, bytes_[i]);
  }

  void error(uint64_t begin, uint64_t end, uint32_t cls) { mark(begin, end, F::kRowErrors, cls); }

  void error(FlexrayField at, uint32_t cls) { error(dataBit(at.first).begin, dataBit(at.first + at.count - 1).end, cls); }

  void tellRest() {
    const uint64_t end = trailing_ ? trailing_->end : frameEnd();
    if (stop_ == Stop::none) {
      const size_t last = bytes_.size() - 1;
      mark(bitsAfter(last, 9), trailing_ ? trailing_->begin : frameEnd(), F::kRowFields, F::kClassFrameEnd);
      if (trailing_) mark(trailing_->begin, trailing_->end, F::kRowFields, F::kClassDts);
    }
    if (complete() && stop_ != Stop::cut) tellFrame(end);
    if (headerCrcWrong()) error(kFlexrayHeaderCrcField, F::kClassWrongHeaderCrc);
    if (complete() && !fittingChannelClass()) {
      error({8 * (bytes_.size() - kFlexrayCrcBytes), 8 * kFlexrayCrcBytes}, F::kClassWrongFrameCrc);
    }
    const uint64_t ninthBit = sync_ + clock_.samples(kHalfBitsToNinthBit);
    if (stop_ == Stop::wrongByteStart) error(ninthBit, frameEnd(), F::kClassWrongByteStart);
    if (stop_ == Stop::wrongFrameEnd) error(ninthBit, frameEnd(), F::kClassWrongFrameEnd);
    if (stop_ == Stop::cut && closed_ == FlexrayClosed::byCaptureEnd) error(sync_, known_, F::kClassFrameCut);
    if (strayFrom_) error(*strayFrom_, edges_.back() + 1, F::kClassWrongFrameEnd);
    if (closed_ == FlexrayClosed::tooLong && edges_.size() % 2 == 1) error(edges_.back(), known_, F::kClassLineLow);
  }

  void tellFrame(uint64_t end) {
    const FlexrayHeader header(bytes_);
    const uint32_t kind = header.value(kFlexrayNullIndicator) == 0 ? F::kClassNullFrame
                          : header.value(kFlexrayStartup) == 1     ? F::kClassStartupFrame
                          : header.value(kFlexraySync) == 1        ? F::kClassSyncFrame
                                                                   : F::kClassFrame;
    mark(edges_[0], end, F::kRowFrames, kind, 0,
         std::format("{}, cycle {}, {} bytes", display_text::withThousands(header.value(kFlexrayId)),
                     header.value(kFlexrayCycle), payloadBytes()));
    reading_.provesBitRate = !headerCrcWrong();
  }

  void tellItems() {
    const FlexrayHeader header(bytes_);
    if (!header.has(kFlexrayId)) return;
    const auto endOf = [this](size_t bit) { return (std::min)(dataBit(bit).end, known_); };
    uint64_t lastEnd = endOf(kFlexrayId.first + kFlexrayId.count - 1);
    const auto put = [this](uint64_t begin, uint64_t end, uint32_t kind, uint64_t value, uint32_t flags = 0) {
      reading_.items.push_back({begin, (std::min)(end, known_), value, kind, flags});
    };
    put(edges_[0], lastEnd, plugin::kItemBegin, header.value(kFlexrayId));
    const bool carriesData = header.has(kFlexrayCycle) && header.value(kFlexrayNullIndicator) == 1;
    for (size_t i = kFlexrayHeaderBytes; carriesData && i < bytes_.size() && i < kFlexrayHeaderBytes + payloadBytes(); ++i) {
      lastEnd = endOf(8 * i + 7);
      put(dataBit(8 * i).begin, lastEnd, plugin::kItemData, bytes_[i]);
    }
    const bool whole = stop_ == Stop::none && !strayFrom_ && !headerCrcWrong() && fittingChannelClass();
    const uint32_t flags = whole ? 0 : plugin::kItemDamaged;
    if (stop_ == Stop::none) {
      put(bitsAfter(bytes_.size() - 1, 9), trailing_ ? trailing_->begin : frameEnd(), plugin::kItemBoundary, 0, flags);
    } else {
      put(lastEnd - 1, lastEnd, plugin::kItemBoundary, 0, flags);
    }
  }

  const FlexrayBitClock& clock_;
  const FlexraySetup& setup_;
  std::span<const uint64_t> edges_;
  uint64_t known_;
  FlexrayClosed closed_;

  uint64_t sync_ = 0;
  Stop stop_ = Stop::none;
  std::vector<uint64_t> syncs_{};
  std::vector<uint8_t> bytes_{};
  std::optional<TrailingSequence> trailing_{};
  std::optional<uint64_t> strayFrom_{};
  FlexrayReading reading_{};
};

}

FlexrayReading readFlexrayFrame(const FlexrayBitClock& clock, const FlexraySetup& setup, const FlexrayElement& element) {
  return FrameReader(clock, setup, element).read();
}

}
