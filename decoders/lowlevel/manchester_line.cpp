/*
 * SPDX-License-Identifier: MIT
 */

#include "manchester_line.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <span>

#include "native_manchester.h"
#include "numbers_as_text.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kLowestSignalBitRate = 500;
constexpr double kMostStretch = 0.3;
constexpr double kMostJitter = 0.12;
constexpr double kClearlyLessStretch = 0.08;

bool isBiphase(ManchesterCode code) {
  return code == ManchesterCode::biphaseMark || code == ManchesterCode::biphaseSpace;
}

ManchesterCode codeOf(std::string_view name) {
  if (name == "thomas") return ManchesterCode::thomas;
  if (name == "biphase_mark") return ManchesterCode::biphaseMark;
  return name == "biphase_space" ? ManchesterCode::biphaseSpace : ManchesterCode::ieee8023;
}

size_t levelOf(const ManchesterEdge& edge) { return edge.level ? 1 : 0; }

uint64_t minusOrZero(uint64_t a, uint64_t b) { return a > b ? a - b : 0; }

std::string rateText(uint64_t bitsPerSecond) {
  if (bitsPerSecond < 1'000) return std::format("{} bit/s", bitsPerSecond);
  const bool isKilo = bitsPerSecond < 1'000'000;
  const uint64_t step = isKilo ? 100 : 100'000;
  const uint64_t tenths = (bitsPerSecond + step / 2) / step;
  return std::format("{}.{} {}", tenths / 10, tenths % 10, isKilo ? "kbit/s" : "Mbit/s");
}

}

void ManchesterLine::widen(std::optional<Sizes>& sizes, uint64_t length) {
  sizes = sizes ? Sizes{(std::min)(sizes->least, length), (std::max)(sizes->most, length)} : Sizes{length, length};
}

bool ManchesterLine::hasBothSizes(const std::optional<Sizes>& sizes) {
  return sizes && 5 * sizes->most >= 7 * sizes->least + 5;
}

void ManchesterLine::TimeRange::take(uint32_t halves, const std::array<std::optional<Sizes>, 2>& byLevel) {
  for (size_t level = 0; level < byLevel.size(); ++level) {
    if (!byLevel[level]) continue;
    const double least = static_cast<double>(byLevel[level]->least);
    const double most = static_cast<double>(byLevel[level]->most);
    const double shortest = halves - kMostJitter, longest = halves + kMostJitter;
    if (level == 1) {
      lower.push_back({most - 1, -longest});
      upper.push_back({least + 1, -shortest});
    } else {
      lower.push_back({-least - 1, shortest});
      upper.push_back({1 - most, longest});
    }
  }
}

std::optional<ManchesterLine::Fit> ManchesterLine::TimeRange::leastStretched() const {
  constexpr int kSteps = 8;
  double low = 0, high = kMostStretch;
  std::optional<Fit> fit;
  if (const auto half = solvedWith(high)) fit = Fit{*half, high};
  if (!fit) return std::nullopt;
  for (int step = 0; step < kSteps; ++step) {
    const double stretch = (low + high) / 2;
    if (const auto half = solvedWith(stretch)) {
      fit = Fit{*half, stretch};
      high = stretch;
    } else {
      low = stretch;
    }
  }
  return fit;
}

std::optional<double> ManchesterLine::TimeRange::solvedWith(double stretch) const {
  double low = 0, high = std::numeric_limits<double>::max();
  std::vector<StretchBound> least = lower, most = upper;
  least.push_back({0, -stretch});
  most.push_back({0, stretch});
  for (const StretchBound& from : least) {
    for (const StretchBound& to : most) {
      const double slope = from.perHalf - to.perHalf, room = to.samples - from.samples;
      if (slope > 0) {
        high = (std::min)(high, room / slope);
      } else if (slope < 0) {
        low = (std::max)(low, room / slope);
      } else if (room < 0) {
        return std::nullopt;
      }
    }
  }
  if (low > high || high <= 0) return std::nullopt;
  return (low + high) / 2;
}

ManchesterSetup::ManchesterSetup(const plugin::DecodeJob& job)
    : code(codeOf(job.option("code"))),
      rateHz((std::max)(job.sampleRateMilliHz / 1000, uint64_t{1})),
      lsbFirst(job.option("bit_order") == "lsb_first"),
      wordBits(static_cast<uint32_t>(job.optionInt("word_bits").value_or(8))),
      sync(job.option("sync")),
      showBits(job.option("show_bits") != "no") {
  const auto bitRate = static_cast<uint64_t>(job.optionInt("bit_rate").value_or(0));
  if (bitRate != 0) {
    givenHalfTimes65536 = job.sampleRateMilliHz * 65536 / (2'000 * bitRate);
    givenHalf = (givenHalfTimes65536 + 65535) / 65536;
    longestHalf = givenHalf;
  } else {
    longestHalf = (std::max)(rateHz * 5 / (4 * 2 * kLowestSignalBitRate), uint64_t{8});
  }
}

uint64_t ManchesterSetup::lateSamples() const {
  constexpr uint64_t kIntervals = 128;
  if (givenHalf != 0) return (kIntervals * 3 / 2 + 8) * givenHalf;
  return (kIntervals + 4) * longestHalf * 7 / 2;
}

uint64_t ManchesterLine::gapSamples() const {
  return halfTimes65536_ != 0 ? halfTimes65536_ * 7 / 2 / 65536 : setup_.longestHalf * 7 / 2;
}

uint64_t ManchesterLine::longestExtrapolation() const { return 2 * setup_.longestHalf; }

void ManchesterLine::edge(uint64_t at, bool level) {
  advance(at);
  if (!inSegment_) {
    startSegment({at, 0, level});
    return;
  }
  if (halfTimes65536_ == 0) {
    acquire(at, level);
  } else {
    lockedInterval({at, 0, level});
  }
}

void ManchesterLine::advance(uint64_t position) {
  if (inSegment_ && position - last_.at > gapSamples()) endSegment(Ended::silence, position);
  while (!held_.empty() && !isRecent(held_.front().to, position)) dropFirstSuspect();
}

void ManchesterLine::startSegment(const ManchesterEdge& first) {
  inSegment_ = true;
  first_ = last_ = first;
  edges_.assign(1, first);
  ++segments_;
  mayBeginBeforeCapture_ = segments_ == 1;
  startAt_ = first.at;
  sizes_ = {};
  dropped_ = {};
}

void ManchesterLine::suspect(uint64_t from, uint64_t to) {
  held_.push_back({from, to, true});
  if (std::ranges::count_if(held_, &HeldError::needsRate) > static_cast<std::ptrdiff_t>(kSuspects)) dropFirstSuspect();
}

void ManchesterLine::tellError(uint64_t from, uint64_t to, uint32_t cls) {
  out_.emit(from, to, NativeManchester::kRowErrors, cls, 0);
  floor_ = (std::max)(floor_, from);
}

void ManchesterLine::phaseNotKnown(uint64_t from, uint64_t to) {
  held_.push_back({from, to, false});
  tellHeldUpToSuspect();
}

void ManchesterLine::tellHeldUpToSuspect() {
  for (; !held_.empty() && !held_.front().needsRate; held_.pop_front()) {
    tellError(held_.front().from, held_.front().to, NativeManchester::kClassPhaseNotKnown);
  }
}

void ManchesterLine::dropFirstSuspect() {
  held_.pop_front();
  tellHeldUpToSuspect();
}

void ManchesterLine::dropAllSuspects() {
  while (!held_.empty()) dropFirstSuspect();
}

void ManchesterLine::tellAllHeld() {
  for (; !held_.empty(); tellHeldUpToSuspect()) {
    const HeldError gap = held_.front();
    held_.pop_front();
    const uint64_t twice = (gap.to - gap.from) * 2 * 65536;
    if (twice > 5 * halfTimes65536_ && twice <= 7 * halfTimes65536_) {
      tellError(gap.from, gap.to, NativeManchester::kClassEdgeMissing);
    }
  }
}

bool ManchesterLine::isRecent(uint64_t at, uint64_t now) const { return now - at <= setup_.lateSamples() / 2; }

bool ManchesterLine::tooLongBeside(uint64_t length, size_t lengthLevel, uint64_t other, size_t otherLevel) const {
  return lengthLevel == otherLevel ? 4 * length > 11 * other + 8 : length > 4 * other + 2;
}

void ManchesterLine::acquire(uint64_t at, bool level) {
  const uint64_t length = at - last_.at;
  const size_t lengthLevel = levelOf(last_);
  for (size_t other = 0; other < sizes_.size(); ++other) {
    if (sizes_[other] && tooLongBeside(length, lengthLevel, sizes_[other]->least, other)) {
      const uint64_t from = last_.at;
      endSegment(Ended::violation, at);
      suspect(from, at);
      startSegment({at, 0, level});
      return;
    }
  }
  for (size_t i = edges_.size() - 1; i-- > 0;) {
    const uint64_t earlier = edges_[i + 1].at - edges_[i].at;
    if (!tooLongBeside(earlier, levelOf(edges_[i]), length, lengthLevel)) continue;
    const uint64_t from = edges_[i].at, to = edges_[i + 1].at;
    dropUpTo(i + 1);
    suspect(from, to);
    break;
  }
  last_ = {at, 0, level};
  edges_.push_back(last_);
  widen(sizes_[lengthLevel], length);
  if (edges_.size() > kKeptEdges) {
    ++dropped_[levelOf(edges_.front())];
    edges_.pop_front();
    first_ = edges_.front();
  }
  lockIfDecided();
}

void ManchesterLine::dropUpTo(size_t edges) {
  if (edges > 1) phaseNotKnown(edges_.front().at, edges_[edges - 1].at);
  edges_.erase(edges_.begin(), edges_.begin() + static_cast<std::ptrdiff_t>(edges));
  first_ = edges_.front();
  startAt_ = first_.at;
  mayBeginBeforeCapture_ = false;
  dropped_ = {};
  measureSizes();
}

void ManchesterLine::measureSizes() {
  sizes_ = {};
  for (size_t i = 0; i + 1 < edges_.size(); ++i) widen(sizes_[levelOf(edges_[i])], edges_[i + 1].at - edges_[i].at);
}

std::optional<uint64_t> ManchesterLine::firstEstimate() const {
  const size_t intervals = edges_.size() - 1;
  if (intervals < kLeastIntervals) return std::nullopt;
  const size_t from = intervals - (std::min)(intervals, kAveragedIntervals);
  std::array<std::optional<Sizes>, 2> recent{};
  for (size_t i = from; i < intervals; ++i) widen(recent[levelOf(edges_[i])], edges_[i + 1].at - edges_[i].at);
  const std::array<bool, 2> spread{hasBothSizes(recent[0]), hasBothSizes(recent[1])};
  if (!spread[0] && !spread[1]) return std::nullopt;

  const auto halvesIn = [this, &recent, &spread](size_t i, uint32_t whole) -> uint32_t {
    const size_t level = levelOf(edges_[i]);
    if (!spread[level]) return whole;
    return 2 * (edges_[i + 1].at - edges_[i].at) >= recent[level]->least + recent[level]->most ? 2 : 1;
  };
  if (spread[0] && spread[1]) {
    uint64_t length = 0, halves = 0;
    for (size_t i = from + (intervals - from) % 2; i < intervals; ++i) {
      length += edges_[i + 1].at - edges_[i].at;
      halves += halvesIn(i, 0);
    }
    return length * 65536 / halves;
  }
  std::array<std::optional<Fit>, 2> fits{};
  for (uint32_t whole = 1; whole <= 2; ++whole) {
    TimeRange range;
    for (uint32_t halves = 1; halves <= 2; ++halves) {
      std::array<std::optional<Sizes>, 2> sized{};
      for (size_t i = from; i < intervals; ++i) {
        if (halvesIn(i, whole) == halves) widen(sized[levelOf(edges_[i])], edges_[i + 1].at - edges_[i].at);
      }
      range.take(halves, sized);
    }
    fits[whole - 1] = range.leastStretched();
  }
  const auto& [shortest, longest] = fits;
  if (!shortest && !longest) return std::nullopt;
  const Fit best = !longest || (shortest && shortest->stretch < longest->stretch) ? *shortest : *longest;
  if (shortest && longest && std::abs(shortest->stretch - longest->stretch) < kClearlyLessStretch) return std::nullopt;
  return static_cast<uint64_t>(best.half * 65536);
}

void ManchesterLine::lockIfDecided() {
  const std::optional<uint64_t> estimate = firstEstimate();
  if (!estimate) return;
  const uint64_t half = *estimate;
  for (size_t i = edges_.size() - 1; i-- > 0;) {
    if ((edges_[i + 1].at - edges_[i].at) * 2 * 65536 <= 7 * half) continue;
    dropUpTo(i + 1);
    lockIfDecided();
    return;
  }
  halfTimes65536_ = half;
  tellAllHeld();
  uint64_t skipped = 0;
  // WHY: Intervals of one level dropped before lock are all one size, or rate would have been taken there.
  for (size_t level = 0; level < sizes_.size(); ++level) {
    if (sizes_[level]) skipped += dropped_[level] * (halvesOf(sizes_[level]->least) >= 2 ? 2 : 1);
  }
  std::deque<ManchesterEdge> kept;
  kept.swap(edges_);
  first_ = last_ = {kept.front().at, skipped, kept.front().level};
  edges_.assign(1, first_);
  for (size_t i = 1; i < kept.size(); ++i) lockedInterval(kept[i]);
}

uint32_t ManchesterLine::halvesOf(uint64_t length) const {
  const uint64_t twice = length * 2 * 65536;
  if (twice < halfTimes65536_) return 0;
  if (twice < 3 * halfTimes65536_) return 1;
  return twice <= 5 * halfTimes65536_ ? 2 : 3;
}

void ManchesterLine::average(uint64_t length, uint32_t halves) {
  averaged_.push_back({length, halves});
  averagedLength_ += length;
  averagedHalves_ += halves;
  if (averaged_.size() > kAveragedIntervals) {
    averagedLength_ -= averaged_.front().length;
    averagedHalves_ -= averaged_.front().halves;
    averaged_.pop_front();
  }
  if (averaged_.size() < kSteadyIntervals || averaged_.size() % 2 != 0) return;
  halfTimes65536_ = (std::min)(averagedLength_ * 65536 / averagedHalves_, setup_.longestHalf * 65536);
}

void ManchesterLine::lockedInterval(ManchesterEdge edge) {
  const uint64_t length = edge.at - last_.at;
  const uint32_t halves = halvesOf(length);
  if (halves == 0 || halves > 2 || (phase_ && halves == 2 && !isAnchor(last_))) {
    lose(edge, halves == 0 ? NativeManchester::kClassEdgeAtWrongPlace : NativeManchester::kClassEdgeMissing);
    return;
  }
  edge.half = last_.half + halves;
  if (setup_.givenHalf == 0) average(length, halves);
  if (phase_) {
    takeEdge(last_, edge);
    last_ = edge;
    return;
  }
  edges_.push_back(edge);
  if (edges_.size() > kKeptEdges) {
    edges_.pop_front();
    first_ = edges_.front();
  }
  if (halves == 2) {
    phase_ = last_.half % 2;
    burst_.piece.from = edges_.front();
    burst_.mayBeginBeforeCapture = mayBeginBeforeCapture_ && startAt_ <= gapSamples();
    for (size_t i = 0; i < edges_.size(); ++i) {
      takeEdge(i > 0 ? std::optional<ManchesterEdge>(edges_[i - 1]) : std::nullopt, edges_[i]);
    }
    edges_.clear();
  }
  last_ = edge;
}

void ManchesterLine::lose(const ManchesterEdge& edge, uint32_t cls) {
  const uint64_t from = last_.at;
  endSegment(Ended::violation, edge.at);
  tellError(from, edge.at, cls);
  startSegment({edge.at, 0, edge.level});
  mayBeginBeforeCapture_ = false;
}

void ManchesterLine::takeEdge(const std::optional<ManchesterEdge>& previous, const ManchesterEdge& edge) {
  if (isBiphase(setup_.code)) {
    if (!isAnchor(edge)) {
      if (open_) open_->middle = edge.at;
      return;
    }
    if (open_) {
      takeBit(open_->anchor.at, edge.at, open_->middle.has_value() == (setup_.code == ManchesterCode::biphaseMark),
              open_->anchor.half);
      if (burst_.end - burst_.piece.begin >= longestPiece()) showPiece(edge);
    }
    open_ = OpenBit{.anchor = edge};
    return;
  }
  if (open_) {
    const ManchesterEdge middle = open_->anchor;
    const uint64_t halves = edge.half - middle.half;
    takeBit(open_->begin.value_or(minusOrZero(middle.at, (edge.at - middle.at) / halves)),
            halves == 1 ? edge.at : (middle.at + edge.at) / 2,
            middle.level == (setup_.code == ManchesterCode::ieee8023), middle.half);
    if (burst_.end - burst_.piece.begin >= longestPiece()) showPiece(edge);
    open_.reset();
  }
  if (!isAnchor(edge)) return;
  open_ = OpenBit{.anchor = edge};
  if (previous) {
    const uint64_t halves = edge.half - previous->half;
    open_->begin = halves == 1 ? previous->at : (previous->at + edge.at) / 2;
    open_->mirrored = (edge.at - previous->at) / halves;
  }
}

void ManchesterLine::closeOpenBit(uint64_t limit) {
  if (!open_) return;
  const OpenBit bit = *open_;
  open_.reset();
  if (!isBiphase(setup_.code)) {
    takeBit(bit.begin.value_or(bit.anchor.at), (std::min)(bit.anchor.at + bit.mirrored, limit),
            bit.anchor.level == (setup_.code == ManchesterCode::ieee8023), bit.anchor.half);
  } else if (bit.middle) {
    takeBit(bit.anchor.at, (std::min)(2 * *bit.middle - bit.anchor.at, limit),
            setup_.code == ManchesterCode::biphaseMark, bit.anchor.half);
  }
}

void ManchesterLine::takeBit(uint64_t begin, uint64_t end, bool value, uint64_t anchorHalf) {
  begin = (std::max)(begin, floor_);
  end = (std::max)(end, begin + 1);
  if (burst_.piece.bits == 0) burst_.piece.begin = begin;
  ++burst_.piece.bits;
  ++burst_.bits;
  burst_.end = end;
  if (setup_.showBits) out_.emit(begin, end, NativeManchester::kRowBits, NativeManchester::kClassBit, value ? 1 : 0);
  takeWordBit(begin, end, value, (anchorHalf - *phase_) / 2);
}

void ManchesterLine::takeWordBit(uint64_t begin, uint64_t end, bool value, uint64_t index) {
  if (!setup_.sync.empty() && !burst_.synced) {
    burst_.syncSeen = burst_.syncSeen << 1 | (value ? 1 : 0);
    ++burst_.syncCount;
    const size_t bits = setup_.sync.size();
    if (burst_.syncCount < bits) return;
    uint64_t wanted = 0;
    for (const char bit : setup_.sync) wanted = wanted << 1 | (bit == '1' ? 1 : 0);
    burst_.synced = (burst_.syncSeen & (~uint64_t{0} >> (64 - bits))) == wanted;
    return;
  }
  if (setup_.sync.empty()) {
    if (burst_.mayBeginBeforeCapture) {
      if (!burst_.saidBeganBefore) {
        out_.emit(begin, end, NativeManchester::kRowErrors, NativeManchester::kClassBeganBefore, 0);
      }
      burst_.saidBeganBefore = true;
      return;
    }
    if (burst_.taken == 0 && index % setup_.wordBits != 0) return;
  }
  if (burst_.taken == 0) burst_.wordBegin = begin;
  if (setup_.lsbFirst) {
    burst_.word |= uint64_t{value} << burst_.taken;
  } else {
    burst_.word = burst_.word << 1 | uint64_t{value};
  }
  if (++burst_.taken < setup_.wordBits) return;
  out_.emit(burst_.wordBegin, end, NativeManchester::kRowWords, NativeManchester::kClassWord, burst_.word);
  words_.put(burst_.wordBegin, end, plugin::kItemData, burst_.word & 0xFFFF'FFFF);
  if (setup_.wordBits > 32) words_.put(burst_.wordBegin, end, plugin::kItemData, burst_.word >> 32);
  burst_.word = 0;
  burst_.taken = 0;
}

uint64_t ManchesterLine::longestPiece() const {
  constexpr uint64_t kHalvesOfThousandBits = 2'000;
  return (std::max)(setup_.rateHz / 2, halfTimes65536_ * kHalvesOfThousandBits / 65536);
}

void ManchesterLine::showPiece(const ManchesterEdge& to) {
  const Piece piece = burst_.piece;
  const uint64_t span = to.at - piece.from.at;
  const uint64_t speed = (setup_.rateHz * (to.half - piece.from.half) + span) / (2 * span);
  const std::string text = std::format("{} {}, {}", display_text::withThousands(piece.bits),
                                       piece.bits == 1 ? "bit" : "bits", rateText(speed));
  out_.emitBytes(piece.begin, burst_.end, NativeManchester::kRowBursts, NativeManchester::kClassBurst,
                 std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
  burst_.piece = {.begin = burst_.end, .bits = 0, .from = to};
}

void ManchesterLine::endSegment(Ended how, uint64_t samples) {
  closeOpenBit(samples);
  if (how != Ended::capture && !phase_ && edges_.size() >= 2) {
    phaseNotKnown(first_.at, last_.at);
  }
  if (burst_.bits != 0) {
    if (how == Ended::capture) {
      words_.put(samples - 1, samples, plugin::kItemBoundary, 0, plugin::kItemDamaged);
    } else {
      const bool incomplete = burst_.taken != 0;
      if (incomplete) {
        out_.emit(burst_.wordBegin, burst_.end, NativeManchester::kRowErrors, NativeManchester::kClassIncompleteWord, 0);
      }
      if (burst_.piece.bits != 0) showPiece(last_);
      words_.put(burst_.end - 1, burst_.end, plugin::kItemBoundary, 0,
                 incomplete || how == Ended::violation ? plugin::kItemDamaged : 0u);
    }
    floor_ = burst_.end;
  }
  inSegment_ = false;
  phase_.reset();
  edges_.clear();
  burst_ = {};
  if (how == Ended::silence) {
    dropAllSuspects();
    halfTimes65536_ = setup_.givenHalfTimes65536;
    averaged_.clear();
    averagedLength_ = 0;
    averagedHalves_ = 0;
  }
}

uint64_t ManchesterLine::oldestOpenAt(uint64_t position) {
  advance(position);
  if (!inSegment_) return minusOrZero(position, longestExtrapolation());
  if (burst_.bits != 0) {
    const uint64_t piece = burst_.piece.bits != 0 ? burst_.piece.begin : burst_.end - 1;
    return burst_.taken != 0 ? (std::min)(piece, burst_.wordBegin) : piece;
  }
  uint64_t oldest = minusOrZero(first_.at, longestExtrapolation());
  return held_.empty() ? oldest : (std::min)(oldest, held_.front().from);
}

void ManchesterLine::finish(uint64_t samples) {
  advance(samples);
  if (!inSegment_) return;
  const bool silent = halfTimes65536_ == 0 && isSilentUndecided(samples);
  endSegment(silent ? Ended::silence : Ended::capture, samples);
  dropAllSuspects();
}

bool ManchesterLine::isSilentUndecided(uint64_t samples) const {
  const size_t level = levelOf(last_);
  return std::ranges::any_of(std::array<size_t, 2>{0, 1}, [&](size_t other) {
    return sizes_[other] && tooLongBeside(samples - last_.at, level, sizes_[other]->least, other);
  });
}

}
