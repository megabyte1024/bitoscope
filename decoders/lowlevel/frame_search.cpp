/*
 * SPDX-License-Identifier: MIT
 */

#include "frame_search.h"

#include <algorithm>
#include <span>
#include <utility>

#include "itm_packets.h"
#include "tpiu_frame.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint32_t kHalfwordBits = 16;
constexpr uint32_t kFrameHalfwords = kTpiuFrameBytes / 2;
constexpr size_t kFewestItmBytes = 512;
constexpr size_t kMostItmBytes = 1536;
constexpr size_t kPacketsPerFlaw = 8;
constexpr size_t kLeastLead = 16;

struct Halfword {
  uint32_t value = 0;
  size_t firstEdge = 0;
};

std::vector<Halfword> halfwordsFrom(std::span<const ClockedLevels> edges, size_t firstEdge, uint32_t dataLines) {
  const size_t edgesInHalfword = kHalfwordBits / dataLines;
  std::vector<Halfword> out;
  out.reserve(edges.size() / edgesInHalfword);
  for (size_t at = firstEdge; at + edgesInHalfword <= edges.size(); at += edgesInHalfword) {
    uint32_t value = 0;
    for (size_t i = 0; i < edgesInHalfword; ++i) value |= edges[at + i].levels << (i * dataLines);
    if (value != kTpiuHalfSync && value != kTpiuFullSyncFirstHalf) out.push_back({value, at});
  }
  return out;
}

struct Judged {
  ItmPlausibility itm;
  bool startIsItm = false;
};

bool isReadable(const ItmPlausibility& itm) {
  return itm.packets > 0 && itm.flaws * kPacketsPerFlaw <= itm.packets;
}

std::optional<Judged> judge(std::span<const Halfword> halfwords, uint32_t itmSource) {
  std::vector<TraceByte> itm;
  itm.reserve(kMostItmBytes + kTpiuFrameBytes);
  size_t bytesBeforeFirstSource = 0;
  uint32_t source = kTpiuUnknownSource;
  while (halfwords.size() >= kFrameHalfwords && itm.size() < kMostItmBytes) {
    TpiuFrameValues frame{};
    for (uint32_t i = 0; i < kFrameHalfwords; ++i) {
      frame[2 * i] = static_cast<uint8_t>(halfwords[i].value);
      frame[2 * i + 1] = static_cast<uint8_t>(halfwords[i].value >> 8);
    }
    if (hasReservedSource(frame)) return std::nullopt;
    source = readTpiuFrame(frame, source, [&](uint32_t, uint32_t of, uint8_t value) {
      if (of == kTpiuUnknownSource) ++bytesBeforeFirstSource;
      if (of == itmSource || of == kTpiuUnknownSource) itm.push_back({0, 1, value});
    });
    halfwords = halfwords.subspan(kFrameHalfwords);
  }
  if (itm.size() < kFewestItmBytes) return std::nullopt;
  const std::span<const TraceByte> bytes(itm);
  const ItmPlausibility start = itmPlausibility(bytes.first(bytesBeforeFirstSource));
  const std::span<const TraceByte> judgedBytes = isReadable(start) ? bytes : bytes.subspan(bytesBeforeFirstSource);
  if (judgedBytes.size() < kFewestItmBytes) return std::nullopt;
  return Judged{itmPlausibility(judgedBytes), bytesBeforeFirstSource > 0 && isReadable(start)};
}

}

bool FrameSearch::add(const ClockedLevels& edge) {
  if (bitsToSkip_ >= dataLines_) {
    bitsToSkip_ -= dataLines_;
    return false;
  }
  edges_.push_back(edge);
  return edges_.size() * dataLines_ >= windowBits_;
}

std::optional<FrameSearch::Found> FrameSearch::search() {
  struct Candidate {
    Judged judged;
    size_t firstEdge = 0;
  };
  std::optional<Candidate> best;
  size_t secondFlaws = SIZE_MAX;
  for (size_t edge = 0; edge < kHalfwordBits / dataLines_; ++edge) {
    const std::vector<Halfword> halfwords = halfwordsFrom(edges_, edge, dataLines_);
    for (uint32_t phase = 0; phase < kFrameHalfwords && phase < halfwords.size(); ++phase) {
      const auto judged = judge(std::span(halfwords).subspan(phase), itmSource_);
      if (!judged) continue;
      if (!best || judged->itm.flaws < best->judged.itm.flaws) {
        if (best) secondFlaws = best->judged.itm.flaws;
        best = Candidate{*judged, halfwords[phase].firstEdge};
      } else {
        secondFlaws = (std::min)(secondFlaws, judged->itm.flaws);
      }
    }
  }
  const bool leads = best && secondFlaws >= 2 * best->judged.itm.flaws + kLeastLead;
  if (!leads || !isReadable(best->judged.itm)) {
    searchLater(best.has_value());
    return std::nullopt;
  }
  std::vector<ClockedLevels> edges = std::exchange(edges_, {});
  edges.erase(edges.begin(), edges.begin() + static_cast<std::ptrdiff_t>(best->firstEdge));
  return Found{std::move(edges), best->judged.startIsItm ? itmSource_ : kTpiuUnknownSource};
}

void FrameSearch::searchLater(bool framesWereJudged) {
  ++failures_;
  if (framesWereJudged && failures_ < kFailuresBeforeSkip) {
    edges_.erase(edges_.begin(), edges_.begin() + static_cast<std::ptrdiff_t>(edges_.size() / 2));
    return;
  }
  if (!framesWereJudged && windowBits_ < kLargestWindowBits) {
    windowBits_ *= 2;
    return;
  }
  skipAfterFailure_ = std::clamp(2 * skipAfterFailure_, uint64_t{kLargestWindowBits}, kLongestSkipBits);
  frameSeemedFound();
}

void FrameSearch::frameSeemedFound() {
  edges_.clear();
  windowBits_ = kFirstWindowBits;
  failures_ = 0;
  bitsToSkip_ = skipAfterFailure_;
}

void FrameSearch::frameProvenGood() {
  skipAfterFailure_ = 0;
  bitsToSkip_ = 0;
}

}
