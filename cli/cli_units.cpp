/*
 * SPDX-License-Identifier: MIT
 */

#include "cli_units.h"

#include "row_spec.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <limits>
#include <span>
#include <system_error>
#include <utility>

#include "capture_plan.h"
#include "mul_div.h"
#include "numbers_as_text.h"
#include "trigger_split.h"
#include "triggered_window.h"
#include "typed_numbers.h"

namespace bitoscope::cli {

namespace {

using display_text::withThousands;
using fixed_math::mulDivCeil;

constexpr uint64_t kMaxU64 = std::numeric_limits<uint64_t>::max();

struct Unit {
  std::string_view suffix;
  uint64_t factor;
};

struct Quantity {
  std::string_view name;
  std::span<const Unit> units_from_largest;
  std::string_view smallest;
  std::string_view at_most;
  std::string_view optional_ending{};
};

constexpr std::array<Unit, 4> kDecimalUnits{{{"g", 1'000'000'000}, {"m", 1'000'000}, {"k", 1'000}, {"", 1}}};
constexpr std::array<Unit, 3> kTimeUnits{{{"s", 1'000}, {"ms", 1}, {"", 1}}};
constexpr std::array<Unit, 4> kByteUnits{{{"gib", 1 << 30}, {"mib", 1 << 20}, {"kib", 1 << 10}, {"", 1}}};

std::string lower(std::string_view text) {
  std::string out(text);
  for (char& c : out) c = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
  return out;
}

bool hasSpace(std::string_view text) { return text.find_first_of(" \t\r\n") != std::string_view::npos; }

std::optional<uint64_t> plainNumber(std::string_view text) {
  if (text.empty() || text.find_first_not_of("0123456789") != std::string_view::npos) return std::nullopt;
  uint64_t value = 0;
  const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (ec != std::errc{}) return std::nullopt;
  return value;
}

std::optional<uint64_t> mulChecked(uint64_t a, uint64_t b) {
  if (a != 0 && b > kMaxU64 / a) return std::nullopt;
  return a * b;
}

std::string withoutFraction(typed_text::TypedNumber number, uint64_t factor, const Quantity& quantity) {
  size_t decimals = std::exchange(number.decimals, 0);
  constexpr int kDigitsAlone = 0;
  const auto digits = typed_text::timesPowerOfTen(number, kDigitsAlone);
  std::optional<uint64_t> smallest = digits ? mulChecked(*digits, factor) : std::nullopt;
  for (; smallest && decimals != 0; --decimals) {
    if (*smallest % 10 != 0) smallest.reset();
    else *smallest /= 10;
  }
  if (!smallest || *smallest == 0) return std::format("smallest step is {}", quantity.smallest);
  const auto unit = std::ranges::find_if(quantity.units_from_largest,
                                         [&](const Unit& u) { return *smallest % u.factor == 0; });
  return std::format("write {}{}", *smallest / unit->factor, unit->suffix);
}

std::expected<uint64_t, std::string> parseQuantity(const Quantity& quantity, std::string_view text) {
  const auto refused = [&](std::string_view why) {
    return std::unexpected(std::format("{}: '{}' is not valid value{}", quantity.name, text, why));
  };
  if (hasSpace(text)) return refused(" (no whitespace is allowed inside value)");
  auto number = typed_text::readNumber(text, quantity.name);
  if (!number) return std::unexpected(number.error());
  std::string suffix = lower(number->unit);
  if (suffix.ends_with(quantity.optional_ending)) suffix.resize(suffix.size() - quantity.optional_ending.size());
  const auto unit = std::ranges::find(quantity.units_from_largest, suffix, &Unit::suffix);
  if (number->digits.empty() || number->negative || unit == quantity.units_from_largest.end()) return refused("");
  if (number->point) {
    return refused(std::format(" (fractions are not supported; {})", withoutFraction(*number, unit->factor, quantity)));
  }
  constexpr int kAsTyped = 0;
  const auto typed = typed_text::timesPowerOfTen(*number, kAsTyped);
  const auto value = typed ? mulChecked(*typed, unit->factor) : std::nullopt;
  if (!value) {
    return std::unexpected(std::format("{}: {} is too large - at most {}", quantity.name, text, quantity.at_most));
  }
  return *value;
}

std::expected<uint64_t, std::string> notZero(std::expected<uint64_t, std::string> value, std::string_view name) {
  if (value && *value == 0) return std::unexpected(std::format("{} must be greater than zero", name));
  return value;
}

std::expected<uint64_t, std::string> parseSamples(std::string_view name, std::string_view text) {
  const std::string most = std::format("{} samples", withThousands(kMaxU64));
  return parseQuantity({name, kDecimalUnits, "1 sample", most}, text);
}

std::expected<uint64_t, std::string> parseMilliseconds(std::string_view name, std::string_view text) {
  const std::string most = std::format("{} seconds", withThousands(kMaxU64 / 1'000));
  return parseQuantity({name, kTimeUnits, "1 ms", most}, text);
}

std::string tooManySamples(uint64_t time_ms, uint64_t rate_milli_hz) {
  return std::format("{} ms at {} is too many samples to count in 64 bits", withThousands(time_ms),
                     display_text::formatFrequency(rate_milli_hz));
}

constexpr uint64_t kMsPerSecondTimesMilli = 1'000'000;

}

std::expected<uint64_t, std::string> parseWholeNumber(std::string_view option, std::string_view text) {
  const auto number = typed_text::readWholeNumber(text, option);
  if (!number && text.contains(',')) return std::unexpected(number.error());
  if (number && number->magnitude && !number->negative && !hasSpace(text)) return *number->magnitude;
  return std::unexpected(std::format("{}: '{}' is not non-negative whole number", option, text));
}

std::expected<uint64_t, std::string> parseSampleRate(std::string_view text) {
  constexpr uint64_t kMaxHz = kMaxU64 / 1'000;
  const std::string most = std::format("{} Hz (wire carries millihertz)", withThousands(kMaxHz));
  const Quantity rate{"samplerate", kDecimalUnits, "1 Hz", most, "hz"};
  const auto hz = notZero(parseQuantity(rate, text), rate.name);
  if (hz && *hz > kMaxHz) {
    return std::unexpected(std::format("{}: {} is too large - at most {}", rate.name, text, most));
  }
  return hz.transform([](uint64_t whole) { return whole * 1'000; });
}

std::expected<uint64_t, std::string> parseSampleCount(std::string_view text) {
  constexpr std::string_view kOption = "--samples";
  return notZero(parseSamples(kOption, text), kOption);
}

std::expected<uint64_t, std::string> parseRepeatCount(std::string_view text) {
  return parseWholeNumber("--repeat", text);
}

std::expected<uint64_t, std::string> parseDurationMs(std::string_view text) {
  constexpr std::string_view kOption = "--time";
  return notZero(parseMilliseconds(kOption, text), kOption);
}

std::expected<uint64_t, std::string> samplesForDuration(uint64_t time_ms, uint64_t rate_milli_hz) {
  if (time_ms == 0 || rate_milli_hz == 0) {
    return std::unexpected("duration and samplerate must both be greater than zero");
  }
  const auto samples = mulDivCeil(time_ms, rate_milli_hz, kMsPerSecondTimesMilli);
  if (!samples) return std::unexpected(tooManySamples(time_ms, rate_milli_hz));
  return *samples;
}

std::expected<uint64_t, std::string> parseSize(std::string_view text) {
  const std::string most = std::format("{} bytes", withThousands(kMaxU64));
  return parseQuantity({"size", kByteUnits, "1 byte", most}, text);
}

std::expected<ChannelSelection, std::string> parseChannelList(std::string_view text) {
  constexpr uint64_t kMaxChannel = 31;
  std::array<std::string, 32> explicit_names;
  uint32_t mask = 0;

  auto number = [&](std::string_view item,
                    std::string_view part) -> std::expected<uint64_t, std::string> {
    const auto value = plainNumber(part);
    if (!value.has_value()) {
      std::string why = std::format("channel list: '{}' is not channel number", item);
      if (item.starts_with("0x") || item.starts_with("0X")) {
        why += "; bitmask is given with --channel-mask, not as list";
      }
      return std::unexpected(why);
    }
    if (*value > kMaxChannel) {
      return std::unexpected(std::format("channel list: channel {} is out of range (0-{})", part, kMaxChannel));
    }
    return *value;
  };

  size_t begin = 0;
  while (true) {
    const size_t comma = text.find(',', begin);
    const std::string_view item =
        text.substr(begin, comma == std::string_view::npos ? std::string_view::npos : comma - begin);
    if (item.empty()) {
      return std::unexpected(std::format("channel list: empty item in '{}'", text));
    }

    std::string_view spec = item;
    std::string_view name;
    bool named = false;
    if (const size_t equals = item.find('='); equals != std::string_view::npos) {
      spec = item.substr(0, equals);
      name = item.substr(equals + 1);
      named = true;
      if (name.empty()) {
        return std::unexpected(std::format("channel list: '{}' has empty name", item));
      }
      if (std::all_of(name.begin(), name.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        return std::unexpected(std::format("channel list: name '{}' in '{}' is made only of digits; digits-only value "
                                           "means device index, so give name with letter, such as D{}", name, item,
                                           name));
      }
      for (const char c : name) {
        if (c == '='|| c == ':' || c == ' ' || c == '\t') {
          return std::unexpected(std::format("channel list: name in '{}' may not contain '=', ':' or whitespace",
                                             item));
        }
      }
    }

    uint64_t first = 0;
    uint64_t last = 0;
    if (const size_t dash = spec.find('-'); dash != std::string_view::npos) {
      if (named) {
        return std::unexpected(std::format("channel list: '{}' names range; name belongs to one channel", item));
      }
      const auto lo = number(item, spec.substr(0, dash));
      if (!lo.has_value()) return std::unexpected(lo.error());
      const auto hi = number(item, spec.substr(dash + 1));
      if (!hi.has_value()) return std::unexpected(hi.error());
      if (*lo > *hi) {
        return std::unexpected(std::format("channel list: range '{}' is reversed", item));
      }
      first = *lo;
      last = *hi;
    } else {
      const auto one = number(item, spec);
      if (!one.has_value()) return std::unexpected(one.error());
      first = last = *one;
    }

    for (uint64_t i = first; i <= last; ++i) {
      mask |= uint32_t{1} << i;
      if (named) explicit_names[i] = std::string(name);
    }

    if (comma == std::string_view::npos) break;
    begin = comma + 1;
  }

  ChannelSelection selection;
  selection.mask = mask;
  for (uint8_t i = 0; i < 32; ++i) {
    if ((mask & (uint32_t{1} << i)) == 0) continue;
    std::string resolved = explicit_names[i].empty() ? std::format("D{}", i) : explicit_names[i];
    for (const Channel& earlier : selection.channels) {
      if (earlier.name == resolved) {
        return std::unexpected(std::format("channel list: name '{}' is given to channels {} and {}", resolved,
                                           earlier.index, i));
      }
    }
    selection.channels.push_back({i, std::move(resolved)});
  }
  return selection;
}

std::expected<std::vector<bitoscope::trigger::ChannelMatch>, std::string>
parseTriggerSpec(std::string_view text) {
  constexpr uint64_t kMaxChannel = 31;
  if (text.empty()) {
    return std::unexpected("--trigger: empty trigger spec");
  }

  std::vector<bitoscope::trigger::ChannelMatch> matches;
  size_t begin = 0;
  while (true) {
    const size_t comma = text.find(',', begin);
    const std::string_view item =
        text.substr(begin, comma == std::string_view::npos ? std::string_view::npos : comma - begin);
    if (item.empty()) {
      return std::unexpected(std::format("--trigger: empty item in '{}'", text));
    }

    const size_t equals = item.find('=');
    if (equals == std::string_view::npos) {
      return std::unexpected(std::format("--trigger: '{}' is not CHANNEL=CONDITION", item));
    }
    const std::string_view channel_text = item.substr(0, equals);
    const std::string_view condition_text = item.substr(equals + 1);
    if (channel_text.empty()) {
      return std::unexpected(std::format("--trigger: '{}' has no channel before '='", item));
    }
    if (condition_text.empty()) {
      return std::unexpected(std::format("--trigger: '{}' has no condition after '='", item));
    }

    const auto channel = plainNumber(channel_text);
    if (!channel.has_value()) {
      return std::unexpected(std::format("--trigger: '{}' is not channel number", channel_text));
    }
    if (*channel > kMaxChannel) {
      return std::unexpected(std::format("--trigger: channel {} is out of range (0-{})", channel_text, kMaxChannel));
    }

    bitoscope::trigger::MatchType type;
    if (condition_text.size() != 1) {
      return std::unexpected(std::format("--trigger: '{}' is not condition (r, f, e, 0 or 1)", condition_text));
    }
    switch (condition_text[0]) {
      case 'r': type = bitoscope::trigger::MatchType::kRising; break;
      case 'f': type = bitoscope::trigger::MatchType::kFalling; break;
      case 'e': type = bitoscope::trigger::MatchType::kEdge; break;
      case '0': type = bitoscope::trigger::MatchType::kZero; break;
      case '1': type = bitoscope::trigger::MatchType::kOne; break;
      default:
        return std::unexpected(std::format("--trigger: '{}' is not condition (r, f, e, 0 or 1)", condition_text));
    }

    for (const bitoscope::trigger::ChannelMatch& earlier : matches) {
      if (earlier.device_channel == *channel) {
        return std::unexpected(std::format("--trigger: channel {} is given more than once", *channel));
      }
    }
    matches.push_back({static_cast<uint32_t>(*channel), type});

    if (comma == std::string_view::npos) break;
    begin = comma + 1;
  }
  return matches;
}

std::expected<TriggerLine, std::string> parseTriggerLine(std::string_view text) {
  const size_t equals = text.rfind('=');
  if (equals != std::string_view::npos && equals != 0) {
    const auto channel = plainNumber(text.substr(equals + 1));
    if (channel.has_value() && *channel <= trigger_row::kMostDeviceChannel) {
      return TriggerLine{std::string(text.substr(0, equals)), static_cast<uint32_t>(*channel)};
    }
  }
  return std::unexpected(std::format("--trigger-line: '{}' is not NAME=CHANNEL with channel 0 to {}", text,
                                     trigger_row::kMostDeviceChannel));
}

std::expected<void, std::string> checkTriggerChannels(const std::vector<bitoscope::trigger::ChannelMatch>& matches,
    const std::vector<Channel>& channels) {
  for (const bitoscope::trigger::ChannelMatch& match : matches) {
    if (std::ranges::find(channels, match.device_channel, &Channel::index) != channels.end()) continue;
    std::string selected;
    for (const Channel& c : channels) {
      if (!selected.empty()) selected += ",";
      selected += std::to_string(c.index);
    }
    return std::unexpected(std::format("--trigger: channel {} is not in selected channels ({})", match.device_channel,
                                       selected));
  }
  return {};
}

std::expected<uint32_t, std::string> parseCaptureRatio(std::string_view text) {
  const auto value = plainNumber(text);
  if (!value.has_value() || *value > 100) {
    return std::unexpected(std::format("--capture-ratio: '{}' is not percentage (0-100)", text));
  }
  return static_cast<uint32_t>(*value);
}

std::expected<uint64_t, std::string> parsePreSampleCount(std::string_view text) {
  return parseSamples("--pre-samples", text);
}

std::expected<uint64_t, std::string> parsePreDurationMs(std::string_view text) {
  return parseMilliseconds("--pre-time", text);
}

uint32_t windowSizeForCapture(bool triggered, uint64_t rate_milli_hz) {
  return triggered ? bitoscope::capture::triggeredWindowSamples(rate_milli_hz)
                   : bitoscope::capture::kSamplesPerWindow;
}

std::expected<TriggerSizes, std::string> sizeTriggerRange(LengthRequest length,
    PreTriggerRequest pre, uint64_t rate_milli_hz, uint32_t samples_per_window) {
  uint64_t L = 0;
  uint64_t P = 0;

  switch (pre.kind) {
    case PreTriggerKind::kRatio: {
      if (pre.ratio_percent > 100) {
        return std::unexpected(std::format("--capture-ratio: {} is not percentage (0-100)", pre.ratio_percent));
      }
      L = length.samples;
      const auto product = mulChecked(L, pre.ratio_percent);
      if (!product.has_value()) {
        return std::unexpected(
            "--capture-ratio: capture length times ratio overflows 64-bit total");
      }
      P = bitoscope::trigger::preTriggerSamplesForRatio(L, pre.ratio_percent);
      break;
    }
    case PreTriggerKind::kPreSamples: {
      L = length.samples;
      P = pre.pre_samples;
      if (P > L) {
        return std::unexpected(std::format("--pre-samples: {} is more than capture length, {} samples",
                                           withThousands(P), withThousands(L)));
      }
      break;
    }
    case PreTriggerKind::kPreTime: {
      if (length.time_ms.has_value()) {
        const uint64_t length_ms = *length.time_ms;
        if (pre.pre_time_ms > length_ms) {
          return std::unexpected(std::format("--pre-time: {} ms is more than --time, {} ms",
                                             withThousands(pre.pre_time_ms), withThousands(length_ms)));
        }
        const auto pre_samples = mulDivCeil(pre.pre_time_ms, rate_milli_hz, kMsPerSecondTimesMilli);
        if (!pre_samples.has_value()) {
          return std::unexpected(std::format("--pre-time: {}", tooManySamples(pre.pre_time_ms, rate_milli_hz)));
        }
        const uint64_t remaining_ms = length_ms - pre.pre_time_ms;
        const auto post_samples = mulDivCeil(remaining_ms, rate_milli_hz, kMsPerSecondTimesMilli);
        if (!post_samples.has_value()) {
          return std::unexpected(std::format("--time: {}", tooManySamples(remaining_ms, rate_milli_hz)));
        }
        P = *pre_samples;
        if (P > kMaxU64 - *post_samples) {
          return std::unexpected(
              "--pre-time/--time: pre-trigger and post-trigger sample counts overflow "
              "64-bit total");
        }
        L = P + *post_samples;
      } else {
        L = length.samples;
        const auto pre_samples = mulDivCeil(pre.pre_time_ms, rate_milli_hz, kMsPerSecondTimesMilli);
        if (!pre_samples.has_value()) {
          return std::unexpected(std::format("--pre-time: {}", tooManySamples(pre.pre_time_ms, rate_milli_hz)));
        }
        P = *pre_samples;
        if (P > L) {
          return std::unexpected(std::format("--pre-time: {} ms is {} samples, more than capture length, {} samples",
                                             withThousands(pre.pre_time_ms), withThousands(P), withThousands(L)));
        }
      }
      break;
    }
  }

  if (L == 0) {
    return std::unexpected("--trigger: capture of zero samples has nothing to trigger in");
  }

  TriggerSizes sizes;
  const bitoscope::trigger::PrePostSplit split = bitoscope::trigger::splitPreTrigger(L, P);
  if (split.pre_was_whole_length) {
    sizes.note = std::format("pre-trigger is {} samples, not {}, so that file ends on trigger sample",
                             withThousands(L - 1), withThousands(L));
  }
  sizes.pre = split.pre;
  sizes.post = split.post;
  sizes.length = L;
  if (L > kMaxU64 - samples_per_window) {
    return std::unexpected("--trigger: requested capture length is too long to plan");
  }
  sizes.plan_total_samples = L + samples_per_window;
  return sizes;
}

}
