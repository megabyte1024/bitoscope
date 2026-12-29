/*
 * SPDX-License-Identifier: MIT
 */

#include "signal_take.h"

#include <algorithm>
#include <new>
#include <string>
#include <utility>

namespace bitoscope::gui_trigger {

namespace {

using Reason = TakeRefusal::Reason;

std::unexpected<TakeRefusal> notRead(std::string why) {
  return std::unexpected(TakeRefusal{Reason::NotRead, 0, std::move(why)});
}

template <typename Result, typename Read>
Result withSource(const OpenLines& open, const SearchedCapture& capture, const Read& read) {
  try {
    const auto source = open(capture);
    if (!source) return notRead(source.error());
    return read(**source);
  } catch (const std::bad_alloc&) {
    return notRead("not enough memory");
  }
}

}

PlaceTake::PlaceTake(OpenLines open, std::function<void(uint64_t)> released, std::function<void()> threadStart)
    : open_(std::move(open)), worker_(std::move(released), std::move(threadStart)) {}

void PlaceTake::look(const SearchedCapture& capture, const SignalPlace& place) {
  forget();
  capture_.emplace(capture);
  looking_ = true;
  worker_.start([open = open_, capture, place](const std::stop_token& stop) {
    return withSource<Taken>(open, capture, [&](const trigger_row::LineSource& source) {
      return foundWhereTaken(triggerOnPlace(source, place, capture.rateMilliHz, stop), source, capture.channels,
                             capture.rateMilliHz, stop);
    });
  });
}

void PlaceTake::update(const SearchedCapture* capture) {
  if (!capture_) return;
  if (capture == nullptr || !capture_->isOf(*capture)) {
    forget();
    return;
  }
  if (!looking_) return;
  if (auto found = worker_.take()) {
    found_ = std::move(*found);
    looking_ = false;
  }
}

void PlaceTake::forget() {
  worker_.stop();
  capture_.reset();
  looking_ = false;
  found_.reset();
  wish_.reset();
}

void PlaceTake::menuClosed() {
  if (!wish_) forget();
}

std::optional<PlaceTake::Due> PlaceTake::due() {
  if (!found_ || !wish_) return std::nullopt;
  Due due{std::move(*found_), *wish_};
  forget();
  return due;
}

PieceTake::PieceTake(OpenLines open, std::function<void(uint64_t)> released, std::function<void()> threadStart)
    : openLines_(std::move(open)), worker_(std::move(released), std::move(threadStart)) {}

void PieceTake::close() {
  open_ = false;
  forget();
  picked_.clear();
}

void PieceTake::forget() {
  worker_.stop();
  work_ = Work::None;
  useAsked_ = false;
  due_.reset();
  captureKey_.reset();
  selected_.reset();
  piece_.reset();
  failure_.reset();
  taken_.reset();
}

void PieceTake::update(const PieceInput& input) {
  if (!open_) return;
  if (input.capture == nullptr || !input.selected) {
    forget();
    return;
  }
  const SelectedPiece selected{(std::min)(input.selected->first, input.selected->last),
                               (std::max)(input.selected->first, input.selected->last)};
  const bool samePlaces = std::ranges::equal(lines_, input.lines, {}, &SignalLine::place, &SignalLine::place);
  const bool sameNames = samePlaces && std::ranges::equal(lines_, input.lines);
  if (!sameNames) lines_.assign(input.lines.begin(), input.lines.end());
  const bool sameSignal = samePlaces && captureKey_ && captureKey_->isOf(*input.capture);
  if (!sameSignal) {
    piece_.reset();
    taken_.reset();
  }
  if (!sameSignal || selected_ != selected) {
    selected_ = selected;
    startedAt_ = input.now;
    look(*input.capture);
  }
  collect();
  if (!sameNames && work_ != Work::Look) rebuild();
  if (std::exchange(useAsked_, false)) check(*input.capture);
}

void PieceTake::look(const SearchedCapture& capture) {
  captureKey_.emplace(capture);
  rateMilliHz_ = capture.rateMilliHz;
  failure_.reset();
  useAsked_ = false;
  work_ = Work::Look;
  done_ = std::make_shared<std::atomic<uint64_t>>(0);
  toRead_ = (selected_->last - selected_->first) * lines_.size();
  std::vector<uint32_t> places;
  for (const SignalLine& line : lines_) places.push_back(line.place);
  worker_.start([open = openLines_, capture, places, selected = *selected_, done = done_](const std::stop_token& stop) {
    return Outcome(withSource<Piece>(open, capture, [&](const trigger_row::LineSource& source) {
      return edgesInPiece(source, places, selected.first, selected.last,
                          [&done](uint64_t samples) { done->store(samples); }, stop);
    }));
  });
}

void PieceTake::check(const SearchedCapture& capture) {
  if (work_ != Work::None || !taken_ || !*taken_) return;
  work_ = Work::Check;
  worker_.start([open = openLines_, capture, taken = *taken_](const std::stop_token& stop) {
    return Outcome(withSource<Taken>(open, capture, [&](const trigger_row::LineSource& source) {
      return foundWhereTaken(taken, source, capture.channels, capture.rateMilliHz, stop);
    }));
  });
}

void PieceTake::collect() {
  if (work_ == Work::None) return;
  auto outcome = worker_.take();
  if (!outcome) return;
  work_ = Work::None;
  if (auto* taken = std::get_if<Taken>(&*outcome)) {
    due_ = *taken;
    taken_ = std::move(*taken);
    return;
  }
  Piece& found = std::get<Piece>(*outcome);
  if (!found) {
    failure_ = std::move(found.error());
    piece_.reset();
    taken_.reset();
    return;
  }
  piece_ = std::move(*found);
  rebuild();
}

void PieceTake::rebuild() {
  if (work_ == Work::Check) {
    worker_.stop();
    work_ = Work::None;
  }
  useAsked_ = false;
  if (!piece_) return;
  choice_.lines = chosenAtFirst(piece_->lines);
  for (size_t line = 0; line < lines_.size(); ++line) {
    const auto picked = picked_.find(lines_[line].channel);
    if (picked != picked_.end()) choice_.lines[line] = picked->second;
  }
  taken_ = triggerFromPiece(*piece_, lines_, choice_, rateMilliHz_);
}

void PieceTake::choose(size_t line, bool chosen) {
  if (line >= lines_.size() || isChosen(line) == chosen) return;
  picked_[lines_[line].channel] = chosen;
  rebuild();
}

void PieceTake::chooseNone() {
  for (const SignalLine& line : lines_) picked_[line.channel] = false;
  rebuild();
}

void PieceTake::setWithLevels(bool levels) {
  if (choice_.withLevels == levels) return;
  choice_.withLevels = levels;
  rebuild();
}

PieceShown PieceTake::shown(std::chrono::steady_clock::time_point now) const {
  PieceShown shown;
  shown.looking = work_ == Work::Look;
  shown.checking = work_ == Work::Check || useAsked_;
  if (shown.looking && now - startedAt_ >= kTakeProgressShownAfter && toRead_ != 0) {
    shown.percent = static_cast<uint32_t>((std::min)(done_->load(), toRead_) * 100 / toRead_);
  }
  shown.failure = failure_;
  shown.piece = piece_ ? &*piece_ : nullptr;
  shown.taken = taken_ ? &*taken_ : nullptr;
  shown.canUse = !shown.looking && !shown.checking && taken_ && *taken_;
  return shown;
}

}
