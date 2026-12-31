/*
 * SPDX-License-Identifier: MIT
 */

#include "row_engine.h"

#include <algorithm>
#include <bit>
#include <format>
#include <new>
#include <utility>

#include "measured_text.h"
#include "mul_div.h"
#include "numbers_as_text.h"

namespace bitoscope::trigger_row {

using words::kBlockWords;
using words::kNoWords;
using words::OutWords;
using words::Word;
using words::Words;

namespace {

constexpr uint64_t kWordSamples = RowEngine::kWindowUnitSamples;
constexpr uint64_t kMostSamplesPerCall = uint64_t{1} << 25;

uint64_t completionsIn(std::span<const Word> words, uint64_t samples) {
  uint64_t count = 0;
  for (size_t i = 0; i * kWordSamples < samples; ++i) {
    const auto left = static_cast<unsigned>((std::min)(samples - i * kWordSamples, kWordSamples));
    count += static_cast<uint64_t>(std::popcount(words[i] & words::below(left)));
  }
  return count;
}

std::optional<uint64_t> firstCompletion(std::span<const Word> words, uint64_t from, uint64_t samples) {
  if (from >= samples) return std::nullopt;
  for (size_t i = from / kWordSamples; i * kWordSamples < samples; ++i) {
    const uint64_t base = i * kWordSamples;
    const Word tooEarly = from > base ? words::below(static_cast<unsigned>(from - base)) : 0;
    const Word left = words[i] & ~tooEarly;
    if (left == 0) continue;
    const uint64_t sample = base + static_cast<unsigned>(std::countr_zero(left));
    return sample < samples ? std::optional(sample) : std::nullopt;
  }
  return std::nullopt;
}

}

RowEngine::StepState::StepState(const BoundStep& step, bool isFirst, BlockConditions& conditions, ItemLanes& lanes)
    : isFirst_(isFirst), ways_(waysOf(step, isFirst, conditions, lanes)), begun_(ways_.ways) {
  if (!step.during.empty() || !step.without.empty()) broken_ = conditions.broken(step.during, step.without);
}

bool RowEngine::StepState::step(BlockConditions& conditions, const ItemLanes& lanes, uint64_t base, Words before,
                                bool anyBefore, OutWords out) {
  std::ranges::fill(out, 0);
  if (!isFirst_ && !anyBefore && (asleep_ || !open())) {
    if (!asleep_) ways_.ways = begun_;
    asleep_ = true;
    return false;
  }
  asleep_ = false;
  const Words broken = broken_ ? conditions.words(*broken_) : Words(kNoWords).first(out.size());
  BlockWords runAndBreaks;
  if (isFirst_) {
    std::ranges::copy(broken, runAndBreaks.begin());
    runAndBreaks[0] |= words::atRun(base);
    before = Words(runAndBreaks).first(out.size());
  }
  Block block{conditions, base, before, broken};
  Word any = 0;
  for (Way& way : ways_.ways) {
    BlockWords completions;
    std::visit([&](auto& each) { each.step(block, std::span(completions).first(out.size())); }, way);
    for (size_t i = 0; i < out.size(); ++i) any |= out[i] |= completions[i];
  }
  if (!ways_.decoded.empty()) any |= stepDecoded(lanes, block, out);
  return any != 0;
}

Word RowEngine::StepState::stepDecoded(const ItemLanes& lanes, const Block& block, OutWords out) {
  Word any = 0;
  for (DecodedWay& way : ways_.decoded) {
    BlockWords completions;
    way.step(block.base, block.previous, block.broken, lanes, std::span(completions).first(out.size()));
    for (size_t i = 0; i < out.size(); ++i) any |= out[i] |= completions[i];
  }
  return any;
}

std::vector<ConditionId> RowEngine::StepState::everyEvent() const {
  if (broken_ || !ways_.decoded.empty()) return {};
  std::vector<ConditionId> events;
  for (const Way& way : ways_.ways) {
    const MomentWay* moment = std::get_if<MomentWay>(&way);
    const std::optional<ConditionId> id = moment ? moment->everyEvent() : std::nullopt;
    if (!id) return {};
    events.push_back(*id);
  }
  return events;
}

bool RowEngine::StepState::keepsNothing() const {
  return ways_.decoded.empty() && std::ranges::all_of(ways_.ways, [](const Way& way) {
    const MomentWay* moment = std::get_if<MomentWay>(&way);
    return moment && moment->keepsNothing();
  });
}

bool RowEngine::StepState::forgotNeededStart() const {
  return std::ranges::any_of(ways_.decoded, &DecodedWay::forgotNeededStart);
}

bool RowEngine::StepState::open() const {
  return std::ranges::any_of(ways_.decoded, &DecodedWay::open) || std::ranges::any_of(ways_.ways, [](const Way& way) {
           return std::visit([](const auto& each) { return each.open(); }, way);
         });
}

size_t RowEngine::StepState::keptBytes() const {
  size_t bytes = 0;
  for (const DecodedWay& way : ways_.decoded) bytes += way.keptBytes();
  for (const Way& way : ways_.ways) bytes += std::visit([](const auto& each) { return each.keptBytes(); }, way);
  return bytes;
}

size_t mostKeptBytes(const BoundRow& row, uint64_t keptLineSamples) {
  if (!row.sources.empty()) return kMostKeptBytes + KeptLines::mostBytes(row.places.size(), keptLineSamples);
  if (row.steps.size() != 1) return kMostKeptBytes;
  BlockConditions conditions;
  ItemLanes lanes({});
  return RowEngine::StepState(row.steps.front(), true, conditions, lanes).keepsNothing() ? 0 : kMostKeptBytes;
}

std::expected<RowEngine, std::string> RowEngine::create(BoundRow row, size_t mostKeptBytes, uint64_t lagSamples) {
  if (row.steps.empty()) return std::unexpected("trigger has no step");
  try {
    return RowEngine(std::move(row), mostKeptBytes, lagSamples);
  } catch (const std::bad_alloc&) {
    return std::unexpected("not enough memory for trigger");
  }
}

RowEngine::RowEngine(BoundRow row, size_t mostKeptBytes, uint64_t lagSamples)
    : row_(std::move(row)),
      mostKeptBytes_(mostKeptBytes),
      lagSamples_(lagSamples),
      lanes_(row_.sources),
      keptLines_(row_.places.size()),
      completions_(row_.steps.size()),
      blockLines_(row_.places.size()),
      partOfWord_(row_.places.size()),
      reached_(row_.steps.size()) {
  for (const BoundStep& step : row_.steps) steps_.emplace_back(step, steps_.empty(), conditions_, lanes_);
  if (steps_.size() == 1) everyEvent_ = conditions_.anyOfSingleTests(steps_.front().everyEvent());
}

size_t RowEngine::keptBytes() const { return eventBytes() + keptLines_.bytes(); }

size_t RowEngine::eventBytes() const {
  size_t bytes = row_.sources.empty() ? 0 : lanes_.bytes();
  for (const StepState& step : steps_) bytes += step.keptBytes();
  return bytes;
}

std::expected<std::optional<uint64_t>, Problem> RowEngine::scan(std::span<const std::span<const uint8_t>> lines,
                                                                uint64_t firstSample, uint64_t samples,
                                                                News news) {
  if (auto refused = refusal(lines, firstSample, samples)) return std::unexpected(*std::move(refused));
  return goOn(lines, samples, news);
}

std::expected<std::optional<uint64_t>, Problem> RowEngine::hear(News news) {
  if (done_) return std::unexpected(Problem{std::nullopt, "trigger has already ended"});
  if (row_.sources.empty() && news.empty()) return std::nullopt;
  return goOn({}, 0, news);
}

RowEngine::Found RowEngine::goOn(Lines lines, uint64_t samples, News news) {
  try {
    Found found = row_.sources.empty() && news.empty() ? scanWindow(lines, samples)
                                                       : scanUpToSources(lines, samples, news);
    given_ += samples;
    done_ = !found || found->has_value();
    if (done_) letGo();
    return found;
  } catch (const std::bad_alloc&) {
    return std::unexpected(givesUp());
  }
}

std::expected<void, Problem> RowEngine::scanAll(std::span<const std::span<const uint8_t>> lines,
                                                uint64_t firstSample, uint64_t samples, const Completed& completed,
                                                News news) {
  completed_ = &completed;
  const auto found = scan(lines, firstSample, samples, news);
  completed_ = nullptr;
  if (!found) return std::unexpected(found.error());
  return {};
}

std::optional<Problem> RowEngine::refusal(Lines lines, uint64_t firstSample, uint64_t samples) const {
  if (done_) return Problem{std::nullopt, "trigger has already ended"};
  if (given_ % kWordSamples != 0) return Problem{std::nullopt, "trigger got samples after last window"};
  if (firstSample != given_) {
    return Problem{std::nullopt, std::format("trigger needs samples from {} on, not from {}",
                                             display_text::withThousands(given_),
                                             display_text::withThousands(firstSample))};
  }
  const uint64_t bytes = samples / 8 + (samples % 8 != 0 ? 1 : 0);
  const bool complete = std::ranges::all_of(lines, [&](std::span<const uint8_t> line) { return line.size() >= bytes; });
  if (lines.size() == row_.places.size() && complete) return std::nullopt;
  return Problem{std::nullopt, "trigger got too few lines or samples"};
}

RowEngine::Found RowEngine::scanUpToSources(Lines lines, uint64_t samples, News news) {
  if (auto broken = lanes_.hear(news)) return std::unexpected(Problem{std::nullopt, *std::move(broken)});
  for (const trigger_items::SourceNews& source : news) {
    if (source.failure && !failure_) failure_ = source.failure;
  }
  if (samples != 0 && !failure_) {
    if (auto late = behind()) return std::unexpected(*std::move(late));
  }
  if (eventBytes() > mostKeptBytes_) return std::unexpected(givesUp());
  const uint64_t end = given_ + samples;
  Found found = scanTo(evaluableTo(end, samples), lines, samples);
  if (stepThatForgot_) return std::unexpected(tooManyEvents(*stepThatForgot_));
  if (!found || *found || !failure_ || evaluableTo(end, samples) != samples_) return found;
  return std::unexpected(Problem{std::nullopt, *failure_});
}

RowEngine::Found RowEngine::scanTo(uint64_t end, Lines lines, uint64_t samples) {
  uint64_t direct = 0;
  if (keptLines_.empty() && end > samples_) {
    direct = end - samples_;
    if (Found found = scanWindow(lines, direct); !found || *found) return found;
  }
  try {
    keptLines_.add(lines, direct, samples - direct);
  } catch (const std::bad_alloc&) {
    return std::unexpected(Problem{std::nullopt, "not enough memory for samples that wait for decoder"});
  }
  while (samples_ < end) {
    const KeptLines::Piece piece = keptLines_.front();
    const uint64_t now = (std::min)(piece.samples, end - samples_);
    if (Found found = scanWindow(piece.lines, now); !found || *found) return found;
    keptLines_.drop(now);
  }
  return std::nullopt;
}

uint64_t RowEngine::evaluableTo(uint64_t given, uint64_t windowSamples) const {
  const uint64_t known = (std::min)(lanes_.knownTo(), given);
  const uint64_t mostNow = samples_ + (std::max)(kMostSamplesPerCall, windowSamples);
  const uint64_t to = (std::min)(known, mostNow);
  return (std::max)(to == given ? to : to / kWordSamples * kWordSamples, samples_);
}

std::optional<Problem> RowEngine::behind() const {
  if (lanes_.knownTo() >= given_ || given_ - lanes_.knownTo() <= lagSamples_) return std::nullopt;
  return slowestIsBehind(lagSamples_);
}

Problem RowEngine::slowestIsBehind(uint64_t samples) const {
  const auto lag =
      static_cast<int64_t>(fixed_math::mulDivFloor(samples, kPicosecondsPerSecondTimesMilli, row_.rateMilliHz));
  return {std::nullopt, std::format("decoder '{}' is {} behind: use lower sample rate or trigger without it",
                                    lanes_.slowestName(), measured_text::formatTimePs(lag))};
}

RowEngine::Found RowEngine::scanWindow(Lines lines, uint64_t samples) {
  const uint64_t inWholeWords = samples / kWordSamples * kWordSamples;
  for (size_t i = 0; i < lines.size(); ++i) blockLines_[i].bytes = lines[i].first(inWholeWords / 8);
  for (uint64_t done = 0; done < inWholeWords;) {
    const uint64_t now = (std::min)(inWholeWords - done, kBlockWords * kWordSamples);
    if (Found found = scanBlock(done / kWordSamples, now); !found || *found) return found;
    done += now;
  }
  if (inWholeWords != 0) carryLastSamples();
  if (inWholeWords == samples) return std::nullopt;
  usePartOfWord(lines, inWholeWords);
  return scanBlock(0, samples - inWholeWords);
}

void RowEngine::usePartOfWord(Lines lines, uint64_t from) {
  for (size_t i = 0; i < lines.size(); ++i) {
    const std::span<const uint8_t> left = lines[i].subspan(from / 8);
    std::ranges::copy(left.first((std::min)(left.size(), sizeof(Word))), partOfWord_[i].begin());
    blockLines_[i].bytes = partOfWord_[i];
  }
}

void RowEngine::carryLastSamples() {
  for (words::LineBytes& line : blockLines_) line.sampleBefore = (line.bytes.back() >> 7) != 0;
}

RowEngine::Found RowEngine::scanBlock(size_t firstWord, uint64_t samples) {
  const std::optional<uint64_t> hit = completionIn(firstWord, samples);
  const uint64_t base = std::exchange(samples_, samples_ + samples);
  if (hit) return base + *hit;
  if (everyEvent_) return std::nullopt;
  if (!row_.sources.empty()) lanes_.forgetEndingBefore(samples_);
  if (eventBytes() > mostKeptBytes_) return std::unexpected(givesUp());
  return std::nullopt;
}

std::optional<uint64_t> RowEngine::completionIn(size_t firstWord, uint64_t samples) {
  const auto words = static_cast<size_t>((samples + kWordSamples - 1) / kWordSamples);
  conditions_.startBlock(blockLines_, firstWord, samples_, words);
  if (everyEvent_) {
    const std::span<const Word> events = conditions_.words(*everyEvent_);
    Word any = 0;
    for (const Word word : events) any |= word;
    if (any == 0) return std::nullopt;
    const std::optional<uint64_t> hit = takeCompletions(events, samples);
    reached_.front() += completionsIn(events, hit ? *hit + 1 : samples);
    return hit;
  }
  runSteps(words);
  if (!row_.sources.empty() && !stepThatForgot_) {
    const auto forgot = std::ranges::find_if(steps_, &StepState::forgotNeededStart);
    if (forgot != steps_.end()) stepThatForgot_ = static_cast<size_t>(forgot - steps_.begin());
  }
  std::optional<uint64_t> hit;
  if (completions_.back().any) hit = takeCompletions(std::span(completions_.back().words).first(words), samples);
  const uint64_t counted = hit ? *hit + 1 : samples;
  for (size_t i = 0; i < completions_.size(); ++i) {
    if (completions_[i].any) reached_[i] += completionsIn(completions_[i].words, counted);
  }
  return hit;
}

std::optional<uint64_t> RowEngine::takeCompletions(std::span<const Word> completions, uint64_t samples) {
  if (completed_ == nullptr) return firstCompletion(completions, armedFrom_ > samples_ ? armedFrom_ - samples_ : 0, samples);
  (*completed_)({samples_, completions, samples});
  return std::nullopt;
}

void RowEngine::runSteps(size_t words) {
  Words before = Words(kNoWords).first(words);
  bool anyBefore = false;
  for (size_t i = 0; i < steps_.size(); ++i) {
    const std::span<Word> out = std::span(completions_[i].words).first(words);
    completions_[i].any = steps_[i].step(conditions_, lanes_, samples_, before, anyBefore, out);
    anyBefore = completions_[i].any;
    before = out;
  }
}

void RowEngine::letGo() {
  steps_.clear();
  lanes_.letGo();
  keptLines_.letGo();
}

Problem RowEngine::givesUp() {
  if (lanes_.bytes() > eventBytes() / 2 && lanes_.knownTo() < given_) {
    done_ = true;
    letGo();
    return slowestIsBehind(given_ - lanes_.knownTo());
  }
  const auto greediest = std::ranges::max_element(steps_, {}, &StepState::keptBytes);
  return tooManyEvents(static_cast<size_t>(greediest - steps_.begin()));
}

Problem RowEngine::tooManyEvents(size_t step) {
  done_ = true;
  letGo();
  return {step, "too many events within its time; use shorter time or rarer event"};
}

}
