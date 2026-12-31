/*
 * SPDX-License-Identifier: MIT
 */

#include "can_frame.h"

#include <algorithm>
#include <array>
#include <bit>

#include "native_can.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kOneSample = uint64_t{1} << CanTiming::kFractionBits;
constexpr uint32_t kStuffRun = 5;
constexpr uint32_t kEndBits = 7;
constexpr std::array<uint32_t, 16> kFdLengths{0, 1, 2, 3, 4, 5, 6, 7, 8, 12, 16, 20, 24, 32, 48, 64};

uint64_t firstSampleOf(uint64_t position) { return (position + CanTiming::kRoundUp) >> CanTiming::kFractionBits; }

uint64_t positionOfEdge(uint64_t sample) { return (sample << CanTiming::kFractionBits) - kOneSample / 2; }

class Checksum {
 public:
  Checksum(uint32_t width, uint32_t polynomial, uint32_t start) : width_(width), polynomial_(polynomial), value_(start) {}
  void add(bool bit) {
    const bool top = ((value_ >> (width_ - 1)) & 1u) != 0;
    value_ = (value_ << 1) & ((1u << width_) - 1);
    if (top != bit) value_ ^= polynomial_;
  }
  uint32_t value() const { return value_; }
  uint32_t width() const { return width_; }

 private:
  uint32_t width_;
  uint32_t polynomial_;
  uint32_t value_;
};

struct LineBit {
  uint64_t begin = 0;
  uint64_t end = 0;
  bool recessive = true;
};

class LineBits {
 public:
  LineBits(const CanTiming& timing, const CanSpan& line)
      : line_(line), samplePoint_(timing.samplePointPercent), length_(timing.slowBit), next_(positionOfEdge(line.edges[0])) {}

  void restart(uint64_t at, uint64_t bitLength) {
    next_ = at;
    length_ = bitLength;
  }

  std::optional<LineBit> read(uint32_t samplePointPercent) {
    LineBit bit{next_, next_ + length_, true};
    const uint64_t intoBit = sampleOffset(samplePointPercent);
    const uint64_t sample = (bit.begin + intoBit) >> CanTiming::kFractionBits;
    if (sample >= line_.samplesKnown) return std::nullopt;
    while (edge_ < line_.edges.size() && line_.edges[edge_] <= sample) ++edge_;
    bit.recessive = nextIsFall();
    if (bit.recessive && edge_ < line_.edges.size()) {
      const uint64_t fall = positionOfEdge(line_.edges[edge_]);
      if (line_.edges[edge_] <= (bit.end + intoBit) >> CanTiming::kFractionBits) {
        const uint64_t most = (std::max)(length_ * (100 - samplePointPercent) / 100, kOneSample);
        bit.end = std::clamp(fall, bit.end - most, bit.end + most);
      }
    }
    next_ = bit.end;
    return bit;
  }
  std::optional<LineBit> read() { return read(samplePoint_); }

  uint64_t position() const { return next_; }
  uint64_t bitLength() const { return length_; }

  std::optional<uint64_t> nextFall() const {
    const size_t at = edge_ + (nextIsFall() ? 0 : 1);
    return at < line_.edges.size() ? std::optional(line_.edges[at]) : std::nullopt;
  }
  std::optional<uint64_t> nextRise() const {
    const size_t at = edge_ + (nextIsFall() ? 1 : 0);
    return at < line_.edges.size() ? std::optional(line_.edges[at]) : std::nullopt;
  }
  uint64_t lastFall() const { return line_.edges[edge_ - (nextIsFall() ? 2 : 1)]; }

 private:
  bool nextIsFall() const { return edge_ % 2 == 0; }

  uint64_t sampleOffset(uint32_t samplePointPercent) const {
    constexpr uint64_t kLeastRestOfBit = kOneSample * 3 / 5;
    return (std::min)(length_ * samplePointPercent / 100, length_ - (std::min)(length_, kLeastRestOfBit));
  }

  const CanSpan& line_;
  uint32_t samplePoint_;
  uint64_t length_;
  uint64_t next_;
  size_t edge_ = 0;
};

struct Field {
  uint64_t begin = 0;
  uint64_t end = 0;
  uint64_t value = 0;
};

class FrameReader {
 public:
  FrameReader(const CanTiming& timing, const CanSpan& line, uint32_t fastStart)
      : timing_(timing), line_(line), fastStart_(fastStart), bits_(timing, line) {}

  CanReading read() {
    if (header() && data() && checksum() && tail()) reading_.frameEnd = firstSampleOf(bits_.position());
    return std::move(reading_);
  }

 private:
  void mark(uint32_t cls, uint64_t begin, uint64_t end, uint64_t value = 0) {
    put(NativeCan::kRowFields, cls, begin, end, value);
  }
  void error(uint32_t cls, uint64_t begin, uint64_t end) {
    begin = (std::max)(begin, errorsEnd_);
    put(NativeCan::kRowErrors, cls, begin, end, 0);
    errorsEnd_ = (std::max)(errorsEnd_, (std::min)(end, line_.samplesKnown));
  }
  void put(uint32_t row, uint32_t cls, uint64_t begin, uint64_t end, uint64_t value) {
    end = (std::min)(end, line_.samplesKnown);
    if (begin < end) reading_.marks.push_back({begin, end, row, cls, value});
  }
  void mark(uint32_t cls, const Field& f) { mark(cls, f.begin, f.end, f.value); }

  uint64_t lastRise() const {
    const size_t n = line_.edges.size();
    return n % 2 == 0 ? line_.edges[n - 1] : line_.samplesKnown;
  }

  void flag(uint32_t cls, uint64_t begin) {
    if (line_.edges.size() % 2 == 0) {
      error(cls, begin, lastRise());
    } else {
      reading_.openFlagBegin = (std::max)(begin, errorsEnd_);
      reading_.openFlagClass = cls;
    }
  }

  bool ranOut(uint32_t bitsLeft) {
    reading_.needsSamplesUpTo = firstSampleOf(bits_.position() + bitsLeft * bits_.bitLength());
    error(NativeCan::kClassFrameCutOff, line_.edges[0], line_.samplesKnown);
    return false;
  }

  void show(const LineBit& bit, uint32_t cls) {
    if (line_.bits) {
      put(NativeCan::kRowBits, cls, firstSampleOf(bit.begin), firstSampleOf(bit.end), bit.recessive ? 1 : 0);
    }
  }

  void count(const LineBit& bit) {
    if (run_ > 0 && bit.recessive == last_) {
      ++run_;
    } else {
      run_ = 1;
      runBegin_ = bit.begin;
    }
    last_ = bit.recessive;
  }

  void flagOfReceivers() {
    const auto fall = bits_.nextFall();
    if (!fall) return;
    const auto after = std::ranges::upper_bound(line_.edges, *fall);
    const uint64_t rise = after != line_.edges.end() ? *after : line_.samplesKnown;
    constexpr uint64_t kHalfBitsOfFlag = 2 * kStuffRun + 1;
    if (rise - *fall >= timing_.slowBitsInSamples(kHalfBitsOfFlag)) flag(NativeCan::kClassErrorFrame, *fall);
  }

  bool violated(const LineBit& bit) {
    show(bit, NativeCan::kClassBit);
    if (bit.recessive) {
      error(NativeCan::kClassStuffError, firstSampleOf(runBegin_), firstSampleOf(bit.end));
      flagOfReceivers();
      return false;
    }
    if (runBegin_ == positionOfEdge(line_.edges[0])) {
      reading_.marks.clear();
      const uint64_t since = line_.edges[0] - (std::min)(line_.previousFrameEnd, line_.edges[0]);
      constexpr uint64_t kHalfBitsForOverload = 5;
      const bool overload = line_.previousFrameEnd > 0 && line_.previousFrameEnd <= line_.edges[0] &&
                            since < timing_.slowBitsInSamples(kHalfBitsForOverload);
      flag(overload ? NativeCan::kClassOverloadFrame : NativeCan::kClassErrorFrame, line_.edges[0]);
      return false;
    }
    flag(NativeCan::kClassErrorFrame, firstSampleOf(runBegin_));
    return false;
  }

  bool takeStuffBit() {
    const auto stuff = bits_.read();
    if (!stuff) return ranOut(0);
    if (stuff->recessive == last_) return violated(*stuff);
    show(*stuff, NativeCan::kClassStuffBit);
    crc17_.add(stuff->recessive);
    crc21_.add(stuff->recessive);
    ++stuffBits_;
    count(*stuff);
    return true;
  }

  std::optional<LineBit> take(std::optional<uint32_t> samplePointPercent = {}) {
    if (run_ == kStuffRun && !takeStuffBit()) return std::nullopt;
    const auto bit = samplePointPercent ? bits_.read(*samplePointPercent) : bits_.read();
    if (!bit) {
      ranOut(0);
      return std::nullopt;
    }
    show(*bit, NativeCan::kClassBit);
    crc15_.add(bit->recessive);
    crc17_.add(bit->recessive);
    crc21_.add(bit->recessive);
    count(*bit);
    return bit;
  }

  std::optional<Field> field(uint32_t bitCount) {
    Field f;
    for (uint32_t i = 0; i < bitCount; ++i) {
      const auto bit = take();
      if (!bit) return std::nullopt;
      if (i == 0) f.begin = firstSampleOf(bit->begin);
      f.end = firstSampleOf(bit->end);
      f.value = (f.value << 1) | (bit->recessive ? 1u : 0u);
    }
    return f;
  }

  bool header() {
    const auto start = field(1);
    if (!start) return false;
    if (start->value != 0) {
      reading_.marks.clear();
      error(NativeCan::kClassFalseStart, line_.edges[0], line_.edges[1]);
      constexpr size_t kEdgesOfSpike = 2;
      reading_.edgesOfFalseStart = kEdgesOfSpike;
      return false;
    }
    mark(NativeCan::kClassStart, *start);
    auto id = field(11);
    if (!id) return false;
    const auto remoteOrFixed = field(1);
    if (!remoteOrFixed) return false;
    const auto extension = field(1);
    if (!extension) return false;
    Field remote = *remoteOrFixed;
    const bool extended = extension->value != 0;
    if (extended) {
      const auto low = field(18);
      if (!low) return false;
      mark(NativeCan::kClassExtendedId, id->begin, low->end, (id->value << 18) | low->value);
      const auto later = field(1);
      if (!later) return false;
      remote = *later;
    } else {
      mark(NativeCan::kClassId, *id);
    }
    const auto fd = field(1);
    if (!fd) return false;
    fd_ = fd->value != 0;
    if (fd_) return fdControl(*fd) && length();
    remote_ = remote.value != 0;
    if (remote_) mark(NativeCan::kClassRemote, remote.begin, remote.end);
    if (extended && !field(1)) return false;
    return length();
  }

  bool fdControl(const Field& fd) {
    const auto reserved = field(1);
    if (!reserved) return false;
    if (reserved->value != 0) {
      auto next = field(1);
      while (next && next->value != 0) next = field(1);
      if (next) error(NativeCan::kClassXl, fd.begin, lastRise());
      return false;
    }
    mark(NativeCan::kClassFd, fd.begin, fd.end);
    constexpr uint32_t kBeforeAnySwitch = 50;
    const auto rate = take(kBeforeAnySwitch);
    if (!rate) return false;
    if (rate->recessive) {
      if (timing_.fastBit < NativeCan::kSamplesPerBit * kOneSample) {
        error(NativeCan::kClassRateTooLow, firstSampleOf(rate->begin), lastRise());
        return false;
      }
      fast_ = true;
      const uint64_t from = fastDataBegin(rate->begin);
      if (line_.bits) reading_.marks.back().end = (std::min)(firstSampleOf(from), line_.samplesKnown);
      mark(NativeCan::kClassRateSwitch, firstSampleOf(rate->begin), firstSampleOf(from));
      bits_.restart(from, timing_.fastBit);
    }
    const auto passive = field(1);
    if (!passive) return false;
    if (passive->value != 0) mark(NativeCan::kClassErrorPassive, passive->begin, passive->end);
    return true;
  }

  uint64_t fastDataBegin(uint64_t switchBegin) {
    const uint64_t slow = timing_.slowBit;
    const uint64_t fast = timing_.fastBit;
    const uint32_t point = timing_.samplePointPercent;
    const uint64_t expected = switchBegin + (slow * point + fast * (100 - point)) / 100;
    const auto fall = bits_.nextFall();
    if (!fall) return expected;
    const uint64_t earliest = switchBegin + slow / 2;
    const uint64_t latest = switchBegin + slow + fast / 4;
    std::vector<uint64_t> possible;
    for (uint64_t back = 0; back < kStuffRun * fast; back += fast) {
      const uint64_t edge = positionOfEdge(*fall);
      if (edge < earliest + back) break;
      if (edge - back <= latest) possible.push_back(edge - back);
    }
    if (possible.empty()) return expected;
    const auto away = [expected](uint64_t at) { return at > expected ? at - expected : expected - at; };
    std::ranges::sort(possible, {}, away);
    reading_.possibleFastStarts = static_cast<uint32_t>(possible.size());
    return possible[(std::min)(size_t{fastStart_}, possible.size() - 1)];
  }

  bool length() {
    const auto code = field(4);
    if (!code) return false;
    constexpr uint64_t kMostClassicBytes = 8;
    bytes_ = fd_ ? kFdLengths[code->value] : static_cast<uint32_t>((std::min)(code->value, kMostClassicBytes));
    mark(NativeCan::kClassLength, code->begin, code->end, bytes_);
    return true;
  }

  bool data() {
    if (remote_) return true;
    for (uint32_t i = 0; i < bytes_; ++i) {
      const auto byte = field(8);
      if (!byte) return false;
      mark(NativeCan::kClassData, *byte);
    }
    return true;
  }

  bool checksum() { return fd_ ? fdChecksum() : classicChecksum(); }

  bool classicChecksum() {
    const uint32_t expected = crc15_.value();
    const auto sent = field(15);
    if (!sent) return false;
    if (run_ == kStuffRun && !takeStuffBit()) return false;
    judge(*sent, expected);
    return true;
  }

  void judge(const Field& sent, uint32_t expected) {
    mark(NativeCan::kClassCrc, sent);
    reading_.checksumGood = sent.value == expected;
    if (!reading_.checksumGood) error(NativeCan::kClassCrcError, sent.begin, sent.end);
  }

  std::optional<LineBit> takeFixed(uint32_t index) {
    constexpr uint32_t kBitsBetweenFixedStuffBits = 4;
    if (index % kBitsBetweenFixedStuffBits == 0) {
      const auto stuff = bits_.read();
      if (!stuff) {
        ranOut(0);
        return std::nullopt;
      }
      if (stuff->recessive == last_) {
        if (!stuff->recessive && dominantLongerThanStuffing()) {
          count(*stuff);
          violated(*stuff);
        } else {
          show(*stuff, NativeCan::kClassBit);
          error(NativeCan::kClassStuffError, firstSampleOf(stuff->begin), firstSampleOf(stuff->end));
          flagOfReceivers();
        }
        return std::nullopt;
      }
      show(*stuff, NativeCan::kClassStuffBit);
      count(*stuff);
    }
    const auto bit = bits_.read();
    if (!bit) {
      ranOut(0);
      return std::nullopt;
    }
    show(*bit, NativeCan::kClassBit);
    count(*bit);
    return bit;
  }

  bool dominantLongerThanStuffing() const {
    const uint64_t rise = bits_.nextRise().value_or(line_.samplesKnown);
    constexpr uint64_t kHalfBits = 2 * kStuffRun + 1;
    return rise - bits_.lastFall() >= timing_.slowBitsInSamples(kHalfBits);
  }

  std::optional<Field> fixedField(uint32_t firstIndex, uint32_t bitCount) {
    Field f;
    for (uint32_t i = 0; i < bitCount; ++i) {
      const auto bit = takeFixed(firstIndex + i);
      if (!bit) return std::nullopt;
      if (i == 0) f.begin = firstSampleOf(bit->begin);
      f.end = firstSampleOf(bit->end);
      f.value = (f.value << 1) | (bit->recessive ? 1u : 0u);
    }
    return f;
  }

  bool fdChecksum() {
    constexpr uint32_t kCountBits = 4;
    const auto counted = fixedField(0, kCountBits);
    if (!counted) return false;
    const uint32_t gray = static_cast<uint32_t>(counted->value >> 1);
    const uint32_t number = gray ^ (gray >> 1) ^ (gray >> 2);
    mark(NativeCan::kClassStuffCount, counted->begin, counted->end, number);
    const bool even = std::popcount(counted->value) % 2 == 0;
    if (!even || number != stuffBits_ % 8) {
      error(NativeCan::kClassStuffCountError, counted->begin, counted->end);
    }
    constexpr uint32_t kMostBytesOfShortChecksum = 16;
    Checksum& crc = bytes_ <= kMostBytesOfShortChecksum ? crc17_ : crc21_;
    for (uint32_t i = kCountBits; i-- > 0;) crc.add(((counted->value >> i) & 1u) != 0);
    const auto sent = fixedField(kCountBits, crc.width());
    if (!sent) return false;
    judge(*sent, crc.value());
    return true;
  }

  bool mustBeRecessive(const LineBit& bit, uint32_t flagClass) {
    show(bit, NativeCan::kClassBit);
    if (bit.recessive) return true;
    const uint64_t begin = firstSampleOf(bit.begin);
    const uint64_t rise = bits_.nextRise().value_or(line_.samplesKnown);
    constexpr uint64_t kHalfBitsOfFlag = 9;
    if (rise >= begin + timing_.slowBitsInSamples(kHalfBitsOfFlag)) {
      flag(flagClass, begin);
    } else if (dominantLongerThanStuffing()) {
      flag(flagClass, bits_.lastFall());
    } else {
      error(NativeCan::kClassFormError, begin, firstSampleOf(bit.end));
    }
    return false;
  }

  bool acknowledge(uint64_t expected) {
    const uint64_t slow = timing_.slowBit;
    const auto fall = bits_.nextFall();
    const auto rise = bits_.nextRise();
    if (fall && positionOfEdge(*fall) < expected + slow) {
      const uint64_t begin = positionOfEdge(*fall);
      const uint64_t end = rise ? positionOfEdge(*rise) : UINT64_MAX;
      const uint64_t atLeast = slow / 2;
      const uint64_t atMost = 5 * slow / 2;
      if (rise && end - begin >= atLeast && end - begin < atMost) {
        bits_.restart(begin, end - begin);
        const auto ack = bits_.read();
        if (!ack) return ranOut(1 + kEndBits);
        show(LineBit{begin, end, false}, NativeCan::kClassBit);
        mark(NativeCan::kClassAck, *fall, *rise);
        bits_.restart(end, slow);
        return true;
      }
    }
    bits_.restart(expected, slow);
    const auto ack = bits_.read();
    if (!ack) return ranOut(1 + kEndBits);
    show(*ack, NativeCan::kClassBit);
    mark(ack->recessive ? NativeCan::kClassNoAck : NativeCan::kClassAck, firstSampleOf(ack->begin), firstSampleOf(ack->end));
    return true;
  }

  bool tail() {
    const uint64_t begin = bits_.position();
    const auto delimiter = bits_.read();
    if (!delimiter) return ranOut(2 + kEndBits);
    const uint32_t point = timing_.samplePointPercent;
    uint64_t ackBegin = delimiter->end;
    LineBit shown = *delimiter;
    if (fast_) {
      ackBegin = begin + (timing_.fastBit * point + timing_.slowBit * (100 - point)) / 100;
      shown.end = ackBegin;
    }
    if (!mustBeRecessive(shown, NativeCan::kClassErrorFrame) || !acknowledge(ackBegin)) return false;
    const auto afterAck = bits_.read();
    if (!afterAck) return ranOut(1 + kEndBits);
    if (!mustBeRecessive(*afterAck, NativeCan::kClassErrorFrame)) return false;
    const uint64_t endBegin = bits_.position();
    for (uint32_t i = 1; i <= kEndBits; ++i) {
      const auto bit = bits_.read();
      if (!bit) return ranOut(1 + kEndBits - i);
      const uint32_t flagClass = i == kEndBits ? NativeCan::kClassOverloadFrame : NativeCan::kClassErrorFrame;
      if (!mustBeRecessive(*bit, flagClass)) return false;
    }
    mark(NativeCan::kClassEnd, firstSampleOf(endBegin), firstSampleOf(bits_.position()));
    if (const auto fall = bits_.nextFall()) flag(NativeCan::kClassOverloadFrame, *fall);
    return true;
  }

  const CanTiming& timing_;
  const CanSpan& line_;
  uint32_t fastStart_;
  LineBits bits_;
  CanReading reading_;

  Checksum crc15_{15, 0x4599, 0};
  Checksum crc17_{17, 0x1685B, 1u << 16};
  Checksum crc21_{21, 0x102899, 1u << 20};
  uint32_t run_ = 0;
  bool last_ = true;
  uint64_t runBegin_ = 0;
  uint32_t stuffBits_ = 0;
  bool fd_ = false;
  bool fast_ = false;
  bool remote_ = false;
  uint32_t bytes_ = 0;
  uint64_t errorsEnd_ = 0;
};

}

CanReading readCanFrame(const CanTiming& timing, const CanSpan& line) {
  CanReading first = FrameReader(timing, line, 0).read();
  for (uint32_t other = 1; !first.checksumGood && other < first.possibleFastStarts; ++other) {
    CanReading next = FrameReader(timing, line, other).read();
    if (next.checksumGood) return next;
  }
  return first;
}

}
