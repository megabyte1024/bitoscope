/*
 * SPDX-License-Identifier: MIT
 */

#include "card_facts.h"

#include <utility>
#include <variant>

#include "asked_text.h"
#include "bound_row.h"
#include "duration_text.h"
#include "mul_div.h"
#include "numbers_as_text.h"
#include "trigger_sentence.h"
#include "unfinished_step.h"

namespace bitoscope::gui_trigger {

using namespace trigger_row;
using trigger_sentence::stepSummary;
using trigger_sentence::unfinishedText;
using i18n::Translator;

namespace {

class Texts {
 public:
  explicit Texts(const Translator& translator) : translator_(translator) {}

  const char* title(StepKind kind) const {
    switch (kind) {
      case StepKind::Edge:
        return tr("Edge");
      case StepKind::Pulse:
        return tr("Pulse");
      case StepKind::Interval:
        return tr("Interval");
      case StepKind::Quiet:
        return tr("Quiet");
      case StepKind::Pattern:
        return tr("Pattern");
      case StepKind::EdgeCount:
        return tr("Edge count");
      case StepKind::SetupHold:
        return tr("Setup and hold");
      case StepKind::Wait:
        return tr("Wait");
      case StepKind::Decoded:
        return tr("Decoded");
      case StepKind::AnyOf:
        return tr("Any of");
    }
    return "";
  }

  const char* purpose(StepKind kind) const {
    switch (kind) {
      case StepKind::Edge:
        return tr("Line rises, falls or changes");
      case StepKind::Pulse:
        return tr("Glitch, or level that lasts too long");
      case StepKind::Interval:
        return tr("Edge comes too soon, too late or not at all");
      case StepKind::Quiet:
        return tr("No edge for some time: clock stopped, bus silent");
      case StepKind::Pattern:
        return tr("Levels of several lines, or value of bus");
      case StepKind::EdgeCount:
        return tr("Certain edge of many, or wrong number of edges");
      case StepKind::SetupHold:
        return tr("Data changes too close to clock edge");
      case StepKind::Wait:
        return tr("Time passes after step before");
      case StepKind::Decoded:
        return tr("Bytes, address, NACK, errors: items of any decoder");
      case StepKind::AnyOf:
        return tr("One of several conditions, whichever comes first");
    }
    return "";
  }

  std::string samples(Duration time, uint64_t count, bool exact, bool up) const {
    const std::string shown = trigger_file::durationText(time);
    const std::string number = display_text::withThousands(count);
    const auto n = static_cast<unsigned long>(count);
    if (exact) return trfn("{0} = {1} sample", "{0} = {1} samples", n, shown, number);
    if (up) return trfn("{0} = {1} sample, rounded up", "{0} = {1} samples, rounded up", n, shown, number);
    return trfn("{0} = {1} sample, rounded down", "{0} = {1} samples, rounded down", n, shown, number);
  }

  std::string belowSample(Duration time, Duration sample) const {
    const std::string shown = trigger_file::durationText(time);
    return trf("{0} is below one sample, {1}", shown, trigger_file::durationText(sample));
  }

 private:
  const char* tr(const char* text) const { return translator_.tr(text); }

  template <typename... Args>
  std::string trf(const char* format, const Args&... args) const {
    return translator_.format(format, args...);
  }

  template <typename... Args>
  std::string trfn(const char* one, const char* many, unsigned long n, const Args&... args) const {
    return translator_.formatN(one, many, n, args...);
  }

  const Translator& translator_;
};

std::optional<TriggerProblem> decodedProblem(const RowSpec& row, size_t step, const RowWords& words) {
  for (const DecoderId id : decodersIn(row.steps[step])) {
    if (id < words.problems.size() && !words.problems[id].empty()) {
      return TriggerProblem{step, words.problems[id], std::nullopt};
    }
  }
  const auto* any = std::get_if<AnyOfStep>(&row.steps[step].kind);
  const size_t parts = any != nullptr ? any->parts.size() : 1;
  for (size_t part = 0; part < parts; ++part) {
    const PlainStep* plain = plainAt(row, any != nullptr ? StepPlace{step, part} : StepPlace{step});
    const auto* decoded = plain != nullptr ? std::get_if<DecodedStep>(plain) : nullptr;
    const trigger_items::Vocabulary* vocabulary = decoded != nullptr ? words.of(decoded->decoder) : nullptr;
    if (vocabulary == nullptr) continue;
    if (const auto named = rowNamed(*vocabulary, decoded->items.row); !named) {
      return TriggerProblem{step, named.error(), std::nullopt};
    }
    if (std::string mistake = askedProblem(decoded->items, *vocabulary); !mistake.empty()) {
      constexpr bool atItems = true;
      return TriggerProblem{step, std::move(mistake), std::nullopt, atItems};
    }
  }
  return std::nullopt;
}

bool roundsUp(const RowSpec& row, const StepPlace& place, TimeRole role) {
  switch (role) {
    case TimeRole::Main:
    case TimeRole::Pause:
    case TimeRole::NotBefore:
      return true;
    case TimeRole::WidthLow: {
      const WidthRule rule = widthAt(row, place)->rule;
      return rule == WidthRule::Between || rule == WidthRule::Longer;
    }
    case TimeRole::WidthHigh:
      return widthAt(row, place)->rule == WidthRule::Outside;
    default:
      return false;
  }
}

}

std::span<const trigger_items::Vocabulary> vocabulariesIn(const Capturing& capturing) {
  if (capturing.words == nullptr) return {};
  return capturing.words->vocabularies;
}

const char* kindTitle(StepKind kind, const Translator& translator) { return Texts(translator).title(kind); }

const char* kindPurpose(StepKind kind, const Translator& translator) { return Texts(translator).purpose(kind); }

std::optional<TriggerProblem> stepProblem(const RowSpec& row, size_t step, const Capturing& capturing) {
  if (step >= row.steps.size()) return std::nullopt;
  if (auto text = unfinishedText(row, step)) return TriggerProblem{step, std::move(*text), std::nullopt};
  if (capturing.words != nullptr) {
    if (auto problem = decodedProblem(row, step, *capturing.words)) return problem;
  }
  if (capturing.rateMilliHz == 0) return std::nullopt;
  RowSpec one{row.lines, {row.steps[step]}, row.decoders};
  const auto bound = trigger_row::bind(one, capturing.deviceChannels, capturing.rateMilliHz, vocabulariesIn(capturing));
  if (bound || !bound.error().step) return std::nullopt;
  const std::optional<Line>& missing = bound.error().notCaptured;
  return TriggerProblem{step, bound.error().text, missing ? std::optional(missing->deviceChannel) : std::nullopt};
}

std::optional<TriggerProblem> triggerProblem(const RowSpec& row, const Capturing& capturing) {
  if (row.steps.empty()) return std::nullopt;
  if (const auto checked = check(row); !checked) {
    for (size_t step = 0; step < row.steps.size() && !checked.error().step; ++step) {
      if (auto problem = stepProblem(row, step, capturing)) return problem;
    }
    return TriggerProblem{checked.error().step, checked.error().text, std::nullopt};
  }
  for (size_t step = 0; step < row.steps.size(); ++step) {
    if (auto problem = stepProblem(row, step, capturing)) return problem;
  }
  return std::nullopt;
}

CardFacts cardFacts(const RowSpec& row, size_t step, const Capturing& capturing, const Translator& translator) {
  const auto kind = kindAt(row, {step});
  if (!kind) return {};
  return {kindTitle(*kind, translator), stepSummary(row, step, translator, vocabulariesIn(capturing)),
          stepProblem(row, step, capturing)};
}

std::string timeInSamples(const RowSpec& row, const StepPlace& place, TimeRole role, uint64_t rateMilliHz,
                          const Translator& translator) {
  const auto time = timeAt(row, place, role);
  if (!time || rateMilliHz == 0) return {};
  const uint64_t down = samplesAtMost(*time, rateMilliHz);
  const uint64_t up = samplesAtLeast(*time, rateMilliHz);
  const Texts texts(translator);
  if (down == 0 && up != 0) {
    const uint64_t sample = (kPicosecondsPerSecondTimesMilli + rateMilliHz - 1) / rateMilliHz;
    return texts.belowSample(*time, {sample});
  }
  bool takesUp = roundsUp(row, place, role);
  if (role == TimeRole::Read) {
    takesUp = fixed_math::mulDivRound(time->picoseconds, rateMilliHz, kPicosecondsPerSecondTimesMilli) == up;
  }
  return texts.samples(*time, takesUp ? up : down, up == down, takesUp);
}

}
