/*
 * SPDX-License-Identifier: MIT
 */

#include "decoder_stack.h"

#include <algorithm>
#include <utility>

namespace bitoscope::trigger_row {

namespace {

class Walk {
 public:
  explicit Walk(std::span<const RowDecoder> decoders) : decoders_(decoders), seen_(decoders.size(), Seen::No) {}

  void from(DecoderId root) {
    enter(root);
    while (!open_.empty()) {
      auto& [decoder, next] = open_.back();
      if (next == decoders_[decoder].reads.end()) {
        seen_[decoder] = Seen::Done;
        lowerFirst_.push_back(decoder);
        open_.pop_back();
        continue;
      }
      const DecoderId read = (next++)->second.decoder;
      if (read < seen_.size() && seen_[read] == Seen::Open && circle_.empty()) keepCircle(read);
      enter(read);
    }
  }

  std::vector<DecoderId> lowerFirst() { return std::move(lowerFirst_); }
  std::vector<DecoderId> circle() { return std::move(circle_); }

 private:
  enum class Seen : uint8_t { No, Open, Done };
  using Reads = std::map<std::string, ReadOutput>;

  void enter(DecoderId decoder) {
    if (decoder >= seen_.size() || seen_[decoder] != Seen::No) return;
    seen_[decoder] = Seen::Open;
    open_.emplace_back(decoder, decoders_[decoder].reads.begin());
  }

  void keepCircle(DecoderId first) {
    auto at = std::ranges::find(open_, first, &std::pair<DecoderId, Reads::const_iterator>::first);
    for (; at != open_.end(); ++at) circle_.push_back(at->first);
  }

  std::span<const RowDecoder> decoders_;
  std::vector<Seen> seen_;
  std::vector<std::pair<DecoderId, Reads::const_iterator>> open_;
  std::vector<DecoderId> lowerFirst_;
  std::vector<DecoderId> circle_;
};

}

std::vector<DecoderId> withThoseTheyRead(std::span<const RowDecoder> decoders, std::span<const DecoderId> named) {
  Walk walk(decoders);
  for (const DecoderId decoder : named) walk.from(decoder);
  return walk.lowerFirst();
}

std::vector<DecoderId> decodersUsed(const RowSpec& row) {
  std::vector<DecoderId> named;
  for (const Step& step : row.steps) {
    const std::vector<DecoderId> more = decodersIn(step);
    named.insert(named.end(), more.begin(), more.end());
  }
  return withThoseTheyRead(row.decoders, named);
}

std::vector<DecoderId> circleIn(std::span<const RowDecoder> decoders) {
  Walk walk(decoders);
  for (DecoderId decoder = 0; decoder < decoders.size(); ++decoder) walk.from(decoder);
  return walk.circle();
}

StackSettings settingsOf(const RowSpec& row, DecoderId decoder) {
  const std::vector<DecoderId> stack = withThoseTheyRead(row.decoders, {{decoder}});
  std::map<DecoderId, DecoderId> places;
  StackSettings settings;
  for (const DecoderId id : stack) {
    const RowDecoder& one = row.decoders[id];
    DecoderSettings made{one.decoder, {}, one.options, one.reads};
    for (const DecoderLine& line : one.lines) {
      made.channels[line.channel] = line.line < row.lines.size() ? row.lines[line.line].deviceChannel : kNoLine;
    }
    for (auto& [input, read] : made.reads) {
      const auto place = places.find(read.decoder);
      read.decoder = place == places.end() ? kNoDecoder : place->second;
    }
    places[id] = static_cast<DecoderId>(settings.size());
    settings.push_back(std::move(made));
  }
  return settings;
}

}
