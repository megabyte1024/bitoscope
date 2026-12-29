/*
 * SPDX-License-Identifier: MIT
 */

#include "diagram_time.h"

#include <optional>
#include <utility>

#include "duration_text.h"
#include "step_access.h"
#include "trigger_edit.h"

namespace bitoscope::gui_trigger {

using namespace trigger_row;
using trigger_file::TriggerFile;

namespace {

struct TypedTime {
  std::optional<WidthRule> rule;
  Duration time;
  Duration high;
};

std::string_view trimmed(std::string_view text) {
  constexpr std::string_view kSpaces = " \t";
  const size_t first = text.find_first_not_of(kSpaces);
  if (first == std::string_view::npos) return {};
  return text.substr(first, text.find_last_not_of(kSpaces) - first + 1);
}

class TimeTyping {
 public:
  TimeTyping(const TriggerFile& trigger, const TimeField& field, const i18n::Translator& translator)
      : trigger_(trigger), field_(field), translator_(translator) {}

  std::expected<TriggerFile, std::string> type(std::string_view text) {
    text = trimmed(text);
    if (field_.role == TimeRole::Within || field_.role == TimeRole::NotBefore) return limit(text);
    if (field_.role == TimeRole::WidthLow || field_.role == TimeRole::WidthHigh) return width(text);
    if (!timeAt(trigger_.row, field_.place, field_.role)) return onCard();
    if (field_.role == TimeRole::Read && text.empty()) {
      setReadSide(trigger_, field_.place, ReadSide::AtEdge);
      return trigger_;
    }
    const bool setupOrHold = field_.role == TimeRole::Setup || field_.role == TimeRole::Hold;
    if (!setupOrHold && field_.role != TimeRole::Main && field_.role != TimeRole::Read) return onCard();
    const auto typed = parsed(text);
    if (!typed) return std::unexpected(typed.error());
    if (typed->rule && !(setupOrHold && typed->rule == WidthRule::Shorter)) {
      return refused(tr("One time is needed here, such as 5 ms"));
    }
    return set(field_.role, typed->time);
  }

 private:
  const char* tr(const char* text) const { return translator_.tr(text); }

  template <typename... Args>
  std::string trf(const char* format, const Args&... args) const {
    return translator_.format(format, args...);
  }

  static std::unexpected<std::string> refused(std::string text) { return std::unexpected(std::move(text)); }

  std::unexpected<std::string> onCard() const { return refused(tr("Change this step on its card")); }

  std::expected<Duration, std::string> time(std::string_view text) const {
    const auto time = trigger_file::parseDuration(text);
    if (time && time->picoseconds == 0) return refused(tr("Time has to be above 0"));
    return time;
  }

  std::expected<TypedTime, std::string> parsed(std::string_view text) const {
    if (text.empty()) return refused(tr("Step needs its time: Delete removes step"));
    TypedTime typed;
    if (text.front() == '<' || text.front() == '>') {
      typed.rule = text.front() == '<' ? WidthRule::Shorter : WidthRule::Longer;
      text.remove_prefix(1);
    }
    constexpr std::string_view kTo = " to ";
    const size_t to = typed.rule ? std::string_view::npos : text.find(kTo);
    const auto first = time(text.substr(0, to));
    if (!first) return refused(first.error());
    typed.time = *first;
    if (to == std::string_view::npos) return typed;
    const auto second = time(text.substr(to + kTo.size()));
    if (!second) return refused(second.error());
    if (*first > *second) return refused(tr("First time is above second one"));
    typed.rule = WidthRule::Between;
    typed.high = *second;
    return typed;
  }

  std::expected<TypedTime, std::string> withPresentRule(std::string_view text, WidthRule present) const {
    auto typed = parsed(text);
    if (!typed || typed->rule) return typed;
    if (present == WidthRule::Between) {
      return refused(trf("Type two times, such as 1 ms to 2 ms, or < {0}", trigger_file::durationText(typed->time)));
    }
    typed->rule = present;
    return typed;
  }

  TriggerFile set(TimeRole role, std::optional<Duration> time) {
    setTime(trigger_, field_.place, role, time);
    return trigger_;
  }

  std::expected<TriggerFile, std::string> limit(std::string_view text) {
    if (timeIn(trigger_.row, field_.place, TimeRole::Within).optional == nullptr) return onCard();
    if (text.empty()) {
      set(TimeRole::Within, std::nullopt);
      return set(TimeRole::NotBefore, std::nullopt);
    }
    const bool least = timeAt(trigger_.row, field_.place, TimeRole::NotBefore).has_value();
    const bool most = timeAt(trigger_.row, field_.place, TimeRole::Within).has_value();
    const WidthRule present = !least ? WidthRule::Shorter : most ? WidthRule::Between : WidthRule::Longer;
    const auto typed = withPresentRule(text, present);
    if (!typed) return refused(typed.error());
    const std::optional<Duration> time = typed->time;
    set(TimeRole::NotBefore, typed->rule == WidthRule::Shorter ? std::nullopt : time);
    return set(TimeRole::Within, typed->rule == WidthRule::Shorter   ? time
                                 : typed->rule == WidthRule::Between ? std::optional(typed->high)
                                                                     : std::nullopt);
  }

  std::expected<TriggerFile, std::string> width(std::string_view text) {
    PlainStep* plain = plainIn(trigger_.row, field_.place);
    const Width* present = plain != nullptr ? widthIn(*plain) : nullptr;
    if (present == nullptr || present->rule == WidthRule::Outside) return onCard();
    const auto typed = withPresentRule(text, present->rule);
    if (!typed) return refused(typed.error());
    setWidthRule(trigger_, field_.place, *typed->rule);
    if (typed->rule == WidthRule::Between) set(TimeRole::WidthHigh, typed->high);
    return set(TimeRole::WidthLow, typed->time);
  }

  TriggerFile trigger_;
  const TimeField& field_;
  const i18n::Translator& translator_;
};

}

std::expected<TriggerFile, std::string> withTypedTime(const TriggerFile& trigger, const TimeField& field,
                                                      std::string_view text, const i18n::Translator& translator) {
  return TimeTyping(trigger, field, translator).type(text);
}

}
