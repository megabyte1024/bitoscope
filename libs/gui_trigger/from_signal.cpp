/*
 * SPDX-License-Identifier: MIT
 */

#include "from_signal.h"

#include <algorithm>
#include <format>
#include <map>
#include <numeric>
#include <optional>
#include <utility>

#include "bound_row.h"
#include "decoder_stack.h"
#include "edge_reader.h"
#include "numbers_as_text.h"
#include "readable_time.h"
#include "step_access.h"

namespace bitoscope::gui_trigger {

using namespace trigger_row;
using Reason = TakeRefusal::Reason;

namespace {

constexpr uint64_t kLeastTogether = 2;
constexpr Duration kSkewTogether{20'000};
constexpr uint64_t kPlaceAlignment = 64;

std::unexpected<TakeRefusal> refused(Reason reason, std::string detail = {}) {
  return std::unexpected(TakeRefusal{reason, 0, std::move(detail)});
}

EdgeKind kindOf(const FoundEdge& edge) { return edge.rising ? EdgeKind::Rising : EdgeKind::Falling; }

Level levelOf(bool high) { return high ? Level::High : Level::Low; }

uint64_t withRoom(uint64_t samples) {
  const uint64_t fifth = samples / 5 + (samples % 5 != 0 ? 1 : 0);
  return samples + (std::max)(fifth, uint64_t{1});
}

bool isShorterThanSample(Duration time, uint64_t rateMilliHz) { return samplesAtMost(time, rateMilliHz) == 0; }

Width widthAround(uint64_t samples, uint64_t rateMilliHz) {
  const uint64_t tenth = samples / 10 + (samples % 10 != 0 ? 1 : 0);
  const uint64_t most = samples + tenth;
  const Duration low = readableAtMost(samples - tenth, rateMilliHz);
  if (isShorterThanSample(low, rateMilliHz)) return {WidthRule::Shorter, readableAtLeast(most + 1, rateMilliHz), {}};
  return {WidthRule::Between, low, readableAtLeast(most, rateMilliHz)};
}

class PlaceTaker {
 public:
  PlaceTaker(const LineSource& source, const SignalPlace& place, uint64_t rateMilliHz, const std::stop_token& stop)
      : reader_(source, place.line.place, stop), place_(place), rate_(rateMilliHz), samples_(source.samples()) {}

  Taken taken() {
    if (place_.sample >= samples_) return refused(Reason::NothingHere);
    std::vector<FoundEdge> close;
    auto read = reader_.edges(place_.nearFirst, place_.nearLast, [&close](const FoundEdge& edge) {
      close.push_back(edge);
      return close.size() <= 2;
    });
    if (!read) return std::unexpected(read.error());
    if (close.size() == 1) return onEdge(close[0]);
    if (close.size() == 2) return onPulse(close[0], close[1].sample);
    if (close.size() > 2) return refused(Reason::EdgesTooClose);
    return onLevel();
  }

 private:
  using MaybeEdge = std::optional<FoundEdge>;

  TakenRow row(PlainStep plain, uint64_t firstSample, uint64_t matchSample) const {
    TakenRow taken{{}, firstSample, matchSample};
    taken.row.steps.push_back(Step{std::move(plain), {}, {}, {}, {}});
    for (const LineSlot& slot : slotsIn(taken.row, {0}, LineRole::Main)) {
      *slot.line = *lineOn(taken.row, Lane{place_.line.channel, place_.line.name});
    }
    return taken;
  }

  TakenRow onEdge(const FoundEdge& edge) const {
    return row(EdgeStep{{{0, kindOf(edge)}}, std::nullopt, {}, 0}, edge.sample - 1, edge.sample);
  }

  TakenRow onPulse(const FoundEdge& begin, uint64_t end) const {
    return row(PulseStep{0, levelOf(begin.rising), widthAround(end - begin.sample, rate_)}, begin.sample - 1, end);
  }

  Taken onLevel() {
    const auto high = reader_.levelAt(place_.sample);
    if (!high) return std::unexpected(high.error());
    const auto began = reader_.lastEdgeUpTo(place_.sample);
    if (!began) return std::unexpected(began.error());
    MaybeEdge ends;
    auto read = reader_.edges(place_.sample + 1, samples_ - 1, [&ends](const FoundEdge& edge) {
      ends = edge;
      return false;
    });
    if (!read) return std::unexpected(read.error());

    const uint64_t begin = began->value_or(0);
    const uint64_t end = ends ? ends->sample : samples_;
    const Duration quiet = readableAtMost((end - begin) / 10 * 9 + (end - begin) % 10 * 9 / 10, rate_);
    const uint64_t quietSamples = samplesAtLeast(quiet, rate_);
    const bool whole = *began && ends;
    if (!isShorterThanSample(quiet, rate_)) {
      const auto longest = whole ? isLongest(begin, end, quietSamples) : true;
      if (!longest) return std::unexpected(longest.error());
      if (*longest) return row(QuietStep{{0}, quiet}, begin == 0 ? 0 : begin - 1, begin + quietSamples);
    }
    if (whole) return onPulse({begin, *high}, end);
    if (*began) return onEdge({begin, *high});
    if (ends) return onEdge(*ends);
    return refused(Reason::NothingHere);
  }

  std::expected<bool, TakeRefusal> isLongest(uint64_t begin, uint64_t end, uint64_t quietSamples) {
    const auto before = reader_.lastEdgeUpTo(begin - 1);
    if (!before) return std::unexpected(before.error());
    const auto inView = reader_.lastEdgeUpTo((std::min)(place_.viewFirst, begin));
    if (!inView) return std::unexpected(inView.error());
    uint64_t runBegin = (std::min)(before->value_or(0), inView->value_or(0));
    const auto isShown = [&](uint64_t run) { return run < place_.viewEnd || run <= end; };
    bool longest = true;
    const auto runEnds = [&](uint64_t at) {
      if (runBegin != begin && at - runBegin > quietSamples) longest = false;
      runBegin = at;
      return longest && isShown(at);
    };
    auto read = reader_.edges(runBegin + 1, samples_ - 1, [&](const FoundEdge& edge) { return runEnds(edge.sample); });
    if (!read) return std::unexpected(read.error());
    if (longest && isShown(runBegin)) runEnds(samples_);
    return longest;
  }

  EdgeReader reader_;
  const SignalPlace& place_;
  uint64_t rate_;
  uint64_t samples_;
};

struct ChosenEdge {
  size_t line = 0;
  FoundEdge edge;
};

struct EdgeGroup {
  std::vector<ChosenEdge> edges;

  uint64_t first() const { return edges.front().edge.sample; }
  uint64_t last() const { return edges.back().edge.sample; }
  bool has(size_t line) const { return std::ranges::contains(edges, line, &ChosenEdge::line); }
};

std::vector<EdgeGroup> groupsOf(const std::vector<ChosenEdge>& edges, uint64_t together) {
  std::vector<EdgeGroup> groups;
  for (size_t at = 0; at < edges.size();) {
    size_t end = at + 1;
    while (end < edges.size() && edges[end].edge.sample == edges[at].edge.sample) ++end;
    const std::span<const ChosenEdge> onSample = std::span(edges).subspan(at, end - at);
    const bool joins =
        !groups.empty() && onSample.front().edge.sample - groups.back().first() <= together &&
        std::ranges::none_of(onSample, [&](const ChosenEdge& one) { return groups.back().has(one.line); });
    if (!joins) groups.emplace_back();
    groups.back().edges.insert(groups.back().edges.end(), onSample.begin(), onSample.end());
    at = end;
  }
  return groups;
}

std::optional<Level> levelThroughout(const LineInPiece& line, uint64_t after, uint64_t last) {
  bool high = line.highAtStart;
  for (const FoundEdge& edge : line.edges) {
    if (edge.sample > last) break;
    if (edge.sample > after) return std::nullopt;
    high = edge.rising;
  }
  return levelOf(high);
}

class PieceSource final : public LineSource {
 public:
  PieceSource(const LineSource& whole, uint64_t first, uint64_t end) : whole_(whole), first_(first), end_(end) {}

  uint64_t samples() const override { return end_ - first_; }
  uint64_t pieceSamples(uint64_t firstSample) const override { return whole_.pieceSamples(first_ + firstSample); }
  std::expected<void, std::string> read(uint32_t place, uint64_t firstSample,
                                        std::span<uint8_t> packed) const override {
    return whole_.read(place, first_ + firstSample, packed);
  }

 private:
  const LineSource& whole_;
  uint64_t first_;
  uint64_t end_;
};

std::expected<uint64_t, Problem> completionsBefore(const BoundRow& row, const LineSource& source, uint64_t first,
                                                   uint64_t end, const std::stop_token& stop) {
  if (end <= first) return 0;
  FindMatchesOptions options;
  options.mostListed = 0;
  const auto matches = findMatches(row, PieceSource(source, first, end), options, stop);
  if (!matches) return std::unexpected(matches.error());
  return matches->reached.back();
}

}

std::string takeRefusalText(const TakeRefusal& refusal, const i18n::Translator& translator) {
  switch (refusal.reason) {
    case Reason::NoLine:
      return translator.tr("Choose lines whose edges trigger waits for");
    case Reason::NoEdge:
      return translator.tr("No edge between cursors on chosen lines");
    case Reason::TooManySteps:
      if (refusal.edges > kMostCountedEdges) {
        return translator.format("More than {0} edges are selected, but trigger has at most {1} steps: select less, "
                                 "or fewer lines",
                                 display_text::withThousands(kMostCountedEdges), kMaxSteps);
      }
      return translator.format("{0} edges are selected, but trigger has at most {1} steps: select less, or fewer lines",
                               display_text::withThousands(refusal.edges), kMaxSteps);
    case Reason::NothingHere:
      return translator.tr("Nothing to trigger on here");
    case Reason::EdgesTooClose:
      return translator.tr("Several edges are here: zoom in to choose one");
    case Reason::NotRead:
      return translator.format("Capture could not be read: {0}", refusal.detail);
    case Reason::NotFound:
      return translator.tr("Trigger is not found where it was taken from: this is fault of program, see log");
    case Reason::Stopped:
      break;
  }
  return {};
}

Taken triggerOnPlace(const LineSource& source, const SignalPlace& place, uint64_t rateMilliHz,
                     const std::stop_token& stop) {
  return PlaceTaker(source, place, rateMilliHz, stop).taken();
}

std::expected<SignalPiece, TakeRefusal> edgesInPiece(const LineSource& source, std::span<const uint32_t> places,
                                                     uint64_t first, uint64_t last,
                                                     const std::function<void(uint64_t)>& progress,
                                                     const std::stop_token& stop) {
  if (first > last) std::swap(first, last);
  SignalPiece piece{first, last, {}};
  if (source.samples() == 0) return piece;
  uint64_t linesDone = 0;
  for (const uint32_t place : places) {
    EdgeReader reader(source, place, stop);
    LineInPiece line;
    const auto high = reader.levelAt((std::min)(first == 0 ? 0 : first - 1, source.samples() - 1));
    if (!high) return std::unexpected(high.error());
    line.highAtStart = *high;
    uint64_t done = linesDone * (last - first);
    const auto count = [&line](const FoundEdge& edge) {
      ++line.edgeCount;
      if (line.edges.size() < kMaxSteps) line.edges.push_back(edge);
      return line.edgeCount <= kMostCountedEdges;
    };
    const auto tell = [&](uint64_t samples) {
      done += samples;
      if (progress) progress(done);
    };
    if (auto read = reader.edges(first, last, count, tell); !read) return std::unexpected(read.error());
    piece.lines.push_back(std::move(line));
    ++linesDone;
    if (progress) progress(linesDone * (last - first));
  }
  return piece;
}

std::vector<bool> chosenAtFirst(std::span<const LineInPiece> lines) {
  std::vector<size_t> quietestFirst(lines.size());
  std::iota(quietestFirst.begin(), quietestFirst.end(), size_t{0});
  std::ranges::stable_sort(quietestFirst, {}, [&](size_t line) { return lines[line].edgeCount; });
  std::vector<bool> chosen(lines.size(), false);
  uint64_t edges = 0;
  for (const size_t line : quietestFirst) {
    edges += lines[line].edgeCount;
    if (edges > kMaxSteps) break;
    chosen[line] = lines[line].edgeCount != 0;
  }
  return chosen;
}

Taken triggerFromPiece(const SignalPiece& piece, std::span<const SignalLine> lines, const PieceChoice& choice,
                       uint64_t rateMilliHz) {
  std::vector<ChosenEdge> edges;
  uint64_t count = 0;
  const auto isChosen = [&](size_t line) { return line < choice.lines.size() && choice.lines[line]; };
  for (size_t line = 0; line < piece.lines.size(); ++line) {
    if (!isChosen(line)) continue;
    count = (std::min)(count + piece.lines[line].edgeCount, kMostCountedEdges + 1);
    for (const FoundEdge& edge : piece.lines[line].edges) edges.push_back({line, edge});
  }
  const bool anyEdge = std::ranges::any_of(piece.lines, [](const LineInPiece& line) { return line.edgeCount != 0; });
  if (anyEdge && !std::ranges::contains(choice.lines, true)) return refused(Reason::NoLine);
  if (count == 0) return refused(Reason::NoEdge);
  const std::unexpected<TakeRefusal> tooMany(TakeRefusal{Reason::TooManySteps, count, {}});
  if (count > edges.size()) return tooMany;
  std::ranges::stable_sort(edges, {}, [](const ChosenEdge& one) { return one.edge.sample; });
  const uint64_t together = (std::max)(kLeastTogether, samplesAtMost(kSkewTogether, rateMilliHz));
  const std::vector<EdgeGroup> groups = groupsOf(edges, together);
  if (groups.size() > kMaxSteps) return tooMany;

  TakenRow taken{{}, groups.front().first() - 1, groups.back().last()};
  const auto idOf = [&](size_t line) { return *lineOn(taken.row, Lane{lines[line].channel, lines[line].name}); };
  for (size_t i = 0; i < groups.size(); ++i) {
    const EdgeGroup& group = groups[i];
    EdgeStep edge;
    for (const ChosenEdge& one : group.edges) edge.edges.push_back({idOf(one.line), kindOf(one.edge)});
    if (group.edges.size() > 1) {
      const uint64_t apart = (std::max)(withRoom(group.last() - group.first()), kLeastTogether);
      edge.allWithin = readableAtLeast(apart, rateMilliHz);
    }
    Step step;
    const uint64_t before = i == 0 ? 0 : groups[i - 1].last();
    if (i > 0) step.atMost = readableAtLeast(withRoom(group.last() - before), rateMilliHz);
    for (size_t line = 0; choice.withLevels && line < piece.lines.size(); ++line) {
      if (!isChosen(line)) continue;
      const auto level = levelThroughout(piece.lines[line], before, group.last());
      if (level) (i == 0 ? edge.other.levels : step.during).push_back({idOf(line), *level});
    }
    step.kind = PlainStep(std::move(edge));
    taken.row.steps.push_back(std::move(step));
  }
  return taken;
}

Taken foundWhereTaken(Taken taken, const LineSource& source, std::span<const uint32_t> channels, uint64_t rateMilliHz,
                      const std::stop_token& stop) {
  if (!taken) return taken;
  const auto notFound = [&](const std::string& why) {
    if (stop.stop_requested()) return refused(Reason::Stopped);
    return refused(Reason::NotFound, std::format("{}, sample {}", why, taken->matchSample));
  };
  const auto row = trigger_row::bind(taken->row, channels, rateMilliHz);
  if (!row) return notFound(problemText(row.error()));
  const uint64_t first = taken->firstSample / kPlaceAlignment * kPlaceAlignment;
  const auto with = completionsBefore(*row, source, first, taken->matchSample + 1, stop);
  if (!with) return notFound(problemText(with.error()));
  const auto without = completionsBefore(*row, source, first, taken->matchSample, stop);
  if (!without) return notFound(problemText(without.error()));
  if (*with == *without) return notFound("no match");
  return taken;
}

DecoderId bringDecoder(RowSpec& row, const RowSpec& from, DecoderId decoder) {
  std::map<DecoderId, DecoderId> places;
  DecoderId place = kNoDecoder;
  for (const DecoderId id : withThoseTheyRead(from.decoders, {{decoder}})) {
    const RowDecoder& wanted = from.decoders[id];
    RowDecoder made{.name = wanted.name, .decoder = wanted.decoder, .options = wanted.options};
    for (const DecoderLine& line : wanted.lines) {
      const Line& there = from.lines[line.line];
      made.lines.push_back({line.channel, *lineOn(row, Lane{there.deviceChannel, there.name})});
    }
    for (const auto& [input, read] : wanted.reads) {
      const auto below = places.find(read.decoder);
      if (below != places.end()) made.reads[input] = {below->second, read.output};
    }
    const auto same = std::ranges::find_if(row.decoders, [&](const RowDecoder& d) {
      return d.decoder == made.decoder && d.options == made.options && d.reads == made.reads &&
             std::ranges::is_permutation(d.lines, made.lines);
    });
    place = static_cast<DecoderId>(same - row.decoders.begin());
    if (same == row.decoders.end()) {
      for (int number = 2; std::ranges::contains(row.decoders, made.name, &RowDecoder::name); ++number) {
        made.name = std::format("{}_{}", wanted.name, number);
      }
      row.decoders.push_back(std::move(made));
    }
    places[id] = place;
  }
  return place;
}

namespace {

void moveDecoders(RowSpec& row, const RowSpec& taken, Step& step) {
  const auto move = [&](PlainStep& plain) {
    if (auto* decoded = std::get_if<DecodedStep>(&plain); decoded && decoded->decoder < taken.decoders.size()) {
      decoded->decoder = bringDecoder(row, taken, decoded->decoder);
    }
  };
  if (auto* plain = std::get_if<PlainStep>(&step.kind)) {
    move(*plain);
  } else {
    for (PlainStep& part : std::get<AnyOfStep>(step.kind).parts) move(part);
  }
}

}

bool addTakenSteps(trigger_file::TriggerFile& trigger, const RowSpec& taken) {
  RowSpec row = trigger.row;
  if (row.steps.size() + taken.steps.size() > kMaxSteps) return false;
  for (Step step : taken.steps) {
    forEachLine(step, [&](LineId& line) {
      const Line& there = taken.lines[line];
      line = *lineOn(row, Lane{there.deviceChannel, there.name});
    });
    moveDecoders(row, taken, step);
    row.steps.push_back(std::move(step));
  }
  trigger.row = std::move(row);
  return true;
}

}
