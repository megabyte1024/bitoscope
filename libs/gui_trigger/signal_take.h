/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "capture_worker.h"
#include "from_signal.h"
#include "searched_capture.h"

namespace bitoscope::gui_trigger {

enum class PlaceWish { Replace, AddStep };

class PlaceTake {
 public:
  explicit PlaceTake(OpenLines open, std::function<void(uint64_t work)> released = {},
                     std::function<void()> threadStart = {});

  void look(const SearchedCapture& capture, const SignalPlace& place);
  void update(const SearchedCapture* capture);
  void forget();

  void choose(PlaceWish wish) { wish_ = wish; }
  void menuClosed();

  struct Due {
    Taken taken;
    PlaceWish wish = PlaceWish::Replace;
  };
  std::optional<Due> due();

  bool looking() const { return looking_; }
  const Taken* found() const { return found_ ? &*found_ : nullptr; }
  bool needsPolling() const { return looking_; }
  std::vector<uint64_t> holding() const { return worker_.holding(); }
  uint64_t memoryBytes() const { return sizeof(*this); }

 private:
  OpenLines open_;
  std::optional<CaptureKey> capture_;
  bool looking_ = false;
  std::optional<Taken> found_;
  std::optional<PlaceWish> wish_;
  CaptureWorker<Taken> worker_;
};

inline constexpr std::chrono::milliseconds kTakeProgressShownAfter{500};

struct SelectedPiece {
  uint64_t first = 0;
  uint64_t last = 0;
  bool operator==(const SelectedPiece&) const = default;
};

struct PieceInput {
  const SearchedCapture* capture = nullptr;
  std::optional<SelectedPiece> selected;
  std::span<const SignalLine> lines;
  std::chrono::steady_clock::time_point now{};
};

struct PieceShown {
  bool looking = false;
  bool checking = false;
  std::optional<uint32_t> percent;
  std::optional<TakeRefusal> failure;
  const SignalPiece* piece = nullptr;
  const Taken* taken = nullptr;
  bool canUse = false;
};

class PieceTake {
 public:
  explicit PieceTake(OpenLines open, std::function<void(uint64_t work)> released = {},
                     std::function<void()> threadStart = {});

  void open() { open_ = true; }
  void close();
  bool isOpen() const { return open_; }

  void update(const PieceInput& input);
  PieceShown shown(std::chrono::steady_clock::time_point now) const;

  std::span<const SignalLine> lines() const { return lines_; }
  bool isChosen(size_t line) const { return line < choice_.lines.size() && choice_.lines[line]; }
  void choose(size_t line, bool chosen);
  void chooseNone();
  bool withLevels() const { return choice_.withLevels; }
  void setWithLevels(bool levels);

  void use() { useAsked_ = true; }
  std::optional<Taken> due() { return std::exchange(due_, std::nullopt); }

  bool needsPolling() const { return work_ != Work::None || useAsked_; }
  std::vector<uint64_t> holding() const { return worker_.holding(); }
  uint64_t memoryBytes() const { return sizeof(*this); }

 private:
  using Piece = std::expected<SignalPiece, TakeRefusal>;
  using Outcome = std::variant<Piece, Taken>;
  enum class Work { None, Look, Check };

  void forget();
  void look(const SearchedCapture& capture);
  void check(const SearchedCapture& capture);
  void collect();
  void rebuild();

  OpenLines openLines_;
  bool open_ = false;
  std::optional<CaptureKey> captureKey_;
  std::optional<SelectedPiece> selected_;
  std::vector<SignalLine> lines_;
  uint64_t rateMilliHz_ = 0;
  std::map<uint32_t, bool> picked_;
  PieceChoice choice_;
  std::optional<SignalPiece> piece_;
  std::optional<TakeRefusal> failure_;
  std::optional<Taken> taken_;
  bool useAsked_ = false;
  std::optional<Taken> due_;
  Work work_ = Work::None;
  std::chrono::steady_clock::time_point startedAt_{};
  std::shared_ptr<std::atomic<uint64_t>> done_;
  uint64_t toRead_ = 0;
  CaptureWorker<Outcome> worker_;
};

}
