/*
 * SPDX-License-Identifier: MIT
 */

#include "espi_link.h"

#include <algorithm>
#include <array>

#include "native_espi.h"

namespace bitoscope::decoders_lowlevel {

namespace {

using N = NativeEspi;

constexpr std::array<uint32_t, 3> kWidths{1, 2, 4};
constexpr uint32_t kQuad = 4;
constexpr uint8_t kQuadLines = 0xC;

}

uint64_t EspiLink::earliestFirstBit(uint64_t selected, uint64_t position) const {
  const uint64_t next = position + 1;
  return next > setup_.restSamples ? (std::max)(selected, next - setup_.restSamples) : selected;
}

void EspiLink::busEvent(uint64_t at, uint32_t cls) { out_.emit(at, at + 1, N::kRowBus, cls, 0); }

void EspiLink::select(uint64_t at) {
  advance(at);
  if (!inReset_) selected_ = Selected{.at = at};
}

void EspiLink::clock(uint64_t at, uint8_t io) {
  advance(at);
  if (!selected_ || selected_->over) return;
  Selected& s = *selected_;
  const uint64_t begin = s.begin ? s.lastRise + 1 : earliestFirstBit(s.at, at);
  s.lastRise = at;
  if (!s.begin) {
    s.begin = begin;
    start(s, at);
    if (s.over) return;
  }
  if (s.reader) return s.reader->clock(begin, at + 1, io);
  prove(s, {begin, at + 1, io}, at);
}

void EspiLink::start(Selected& s, uint64_t at) {
  const bool quadLines = (setup_.lines & kQuadLines) == kQuadLines;
  if (width_ == kQuad && !quadLines) {
    out_.emit(*s.begin, at + 1, N::kRowErrors, N::kClassLinesMissing, 0);
    s.over = true;
    return;
  }
  if (width_ && !doubted_) {
    s.reader.emplace(EspiTransaction::Setup{*width_, setup_.lines, &out_, &crc_}, *s.begin);
    return;
  }
  const auto candidate = [&](uint32_t width) {
    s.candidates.emplace_back(EspiTransaction::Setup{width, setup_.lines}, *s.begin);
  };
  if (width_) candidate(*width_);
  for (const uint32_t width : kWidths) {
    if (width != width_ && (width != kQuad || quadLines)) candidate(width);
  }
}

void EspiLink::prove(Selected& s, const Held& now, uint64_t at) {
  if (s.candidates.empty()) return;
  s.held.push_back(now);
  for (EspiTransaction& candidate : s.candidates) {
    candidate.clock(now.begin, now.end, now.io);
    if (candidate.proof() == EspiProof::proven) return adopt(s, candidate.width(), at);
  }
  std::erase_if(s.candidates, [](const EspiTransaction& t) { return t.proof() == EspiProof::disproven; });
  if (s.candidates.empty()) giveUpProof(s, at);
}

void EspiLink::adopt(Selected& s, uint32_t width, uint64_t at) {
  width_ = width;
  doubted_ = false;
  out_.muteResultsEndingBefore(at + 1 > setup_.lateSamples ? at + 1 - setup_.lateSamples : 0);
  s.reader.emplace(EspiTransaction::Setup{width, setup_.lines, &out_, &crc_}, *s.begin);
  for (const Held& held : s.held) s.reader->clock(held.begin, held.end, held.io);
  out_.muteResultsEndingBefore(0);
  s.candidates.clear();
  s.held.clear();
}

void EspiLink::giveUpProof(Selected& s, uint64_t at) {
  if (width_ && !s.held.empty()) return adopt(s, *width_, at);
  s.candidates.clear();
  s.held.clear();
}

void EspiLink::finish(Selected& s, uint64_t at, uint64_t end) {
  if (!s.reader) giveUpProof(s, at);
  if (s.reader) s.reader->cut(end);
  s.over = true;
}

void EspiLink::release(uint64_t at) {
  advance(at);
  if (!selected_) return;
  Selected& s = *selected_;
  if (!s.over) finish(s, at, at + 1);
  if (s.reader) {
    if (provesWidth_ && s.reader->suspect()) doubted_ = true;
    apply(s.reader->settings());
  }
  selected_.reset();
}

void EspiLink::apply(const EspiSettings& settings) {
  if (settings.width) {
    width_ = settings.width;
    doubted_ = false;
  }
  if (settings.crcOn) crc_.switched(*settings.crcOn);
  if (settings.alertOnPin) alertOnPin_ = *settings.alertOnPin;
}

void EspiLink::advance(uint64_t position) {
  position_ = (std::max)(position_, position);
  if (!selected_ || selected_->over || !selected_->begin) return;
  Selected& s = *selected_;
  if (position < s.lastRise || position - s.lastRise < setup_.restSamples) return;
  finish(s, position, s.lastRise + setup_.restSamples);
}

uint64_t EspiLink::oldestOpen() const {
  if (!selected_ || selected_->over) return UINT64_MAX;
  return selected_->begin ? *selected_->begin : earliestFirstBit(selected_->at, position_);
}

void EspiLink::ioFell(uint64_t at) {
  advance(at);
  if (!inReset_ && !setup_.alertPin && !alertOnPin_) busEvent(at, N::kClassAlertIo);
}

void EspiLink::alertFell(uint64_t at) {
  advance(at);
  if (!inReset_) busEvent(at, N::kClassAlertPin);
}

void EspiLink::resetChanged(uint64_t at, bool high) {
  advance(at);
  busEvent(at, high ? N::kClassResetReleased : N::kClassResetAsserted);
  inReset_ = !high;
  selected_.reset();
  apply({.width = 1, .crcOn = false, .alertOnPin = false});
}

}
