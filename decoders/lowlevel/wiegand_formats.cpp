/*
 * SPDX-License-Identifier: MIT
 */

#include "wiegand_formats.h"

#include <algorithm>
#include <array>
#include <bit>
#include <format>
#include <string>

#include "native_wiegand.h"
#include "numbers_as_text.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint32_t kMostValueBits = 64;

constexpr uint32_t idOf(WiegandClass cls) { return static_cast<uint32_t>(cls); }

struct Parity {
  uint32_t at = 0;
  bool odd = false;
  uint64_t over = 0;
};

struct Format {
  uint32_t bits = 0;
  WiegandClass cls{};
  std::array<Parity, 3> parities{};
  uint32_t parityCount = 0;
  uint32_t facilityAt = 0;
  uint32_t facilityBits = 0;
  uint32_t cardAt = 0;
  uint32_t cardBits = 0;
};

template <typename Holds>
constexpr uint64_t positions(uint32_t bits, Holds holds) {
  uint64_t mask = 0;
  for (uint32_t i = 0; i < bits; ++i) {
    if (holds(i)) mask |= uint64_t{1} << (bits - 1 - i);
  }
  return mask;
}

constexpr Parity span(uint32_t bits, uint32_t at, bool odd, uint32_t first, uint32_t last) {
  return {at, odd, positions(bits, [=](uint32_t i) { return i >= first && i <= last; })};
}

// WHY: Corporate 1000 skips every third bit in two of its parity sums, each from another start.
constexpr Parity thirds(uint32_t at, bool odd, uint32_t first) {
  return {at, odd, positions(35, [=](uint32_t i) { return i == at || (i >= first && i <= 33 && (i - first) % 3 != 2); })};
}

constexpr Format halves(uint32_t bits, WiegandClass cls, uint32_t lastOfEven, uint32_t firstOfOdd,
                        uint32_t facilityBits, uint32_t cardBits) {
  return {.bits = bits,
          .cls = cls,
          .parities = {span(bits, 0, false, 0, lastOfEven), span(bits, bits - 1, true, firstOfOdd, bits - 1)},
          .parityCount = 2,
          .facilityAt = 1,
          .facilityBits = facilityBits,
          .cardAt = 1 + facilityBits,
          .cardBits = cardBits};
}

constexpr auto kFormats = std::to_array<Format>({
    halves(26, WiegandClass::h10301, 12, 13, 8, 16),
    halves(34, WiegandClass::h10306, 16, 17, 16, 16),
    {.bits = 35,
     .cls = WiegandClass::corporate1000,
     .parities = {span(35, 0, true, 0, 34), thirds(1, false, 2), thirds(34, true, 1)},
     .parityCount = 3,
     .facilityAt = 2,
     .facilityBits = 12,
     .cardAt = 14,
     .cardBits = 20},
    halves(37, WiegandClass::h10304, 18, 18, 16, 19),
    halves(37, WiegandClass::h10302, 18, 18, 0, 35),
});

const Format* formatFor(size_t bits, WiegandLayout layout) {
  const auto found = std::ranges::find_if(kFormats, [=](const Format& f) {
    if (f.bits != bits) return false;
    if (f.bits != 37) return true;
    return (f.cls == WiegandClass::h10302) == (layout == WiegandLayout::h10302);
  });
  return found == kFormats.end() ? nullptr : &*found;
}

// WHY: Only 26 bits have one public layout; other lengths with wrong parity may just be another layout.
bool isLayoutCertain(const Format& f, WiegandLayout layout) {
  return f.cls == WiegandClass::h10301 || (f.bits == 37 && layout == WiegandLayout::h10302);
}

uint64_t numberOf(std::span<const WiegandBit> bits) {
  uint64_t value = 0;
  for (const WiegandBit& bit : bits) value = value << 1 | (bit.value ? 1 : 0);
  return value;
}

std::string hexOf(std::span<const WiegandBit> bits) {
  std::string text = "0x";
  for (size_t at = 0; at < bits.size();) {
    const size_t rest = bits.size() - at;
    const size_t count = rest % 4 == 0 ? 4 : rest % 4;
    text += "0123456789ABCDEF"[numberOf(bits.subspan(at, count))];
    at += count;
  }
  return text;
}

}

std::vector<plugin::AnnotationClass> wiegandClasses() {
  using C = WiegandClass;
  using F = plugin::ValueFormat;
  using A = plugin::AnnotationRole;
  constexpr uint32_t bits = NativeWiegand::kRowBits, fields = NativeWiegand::kRowFields,
                     messages = NativeWiegand::kRowMessages, errors = NativeWiegand::kRowErrors;
  std::vector<plugin::AnnotationClass> all;
  const auto add = [&all](C cls, std::string name, uint32_t row, A role, F format = F::none) {
    all.push_back({.id = idOf(cls), .name = std::move(name), .format = format, .role = role, .rows = {row}});
  };
  add(C::zero, "0", bits, A::bit);
  add(C::one, "1", bits, A::bit);
  add(C::facilityCode, "Facility code", fields, A::data, F::decimal);
  add(C::cardNumber, "Card number", fields, A::data, F::decimal);
  add(C::evenParity, "Even parity", fields, A::info, F::decimal);
  add(C::oddParity, "Odd parity", fields, A::info, F::decimal);
  add(C::key, "Key", messages, A::data, F::decimal);
  add(C::keyStar, "Key: *", messages, A::data);
  add(C::keyHash, "Key: #", messages, A::data);
  add(C::h10301, "26 bits H10301", messages, A::data, F::text);
  add(C::h10306, "34 bits H10306", messages, A::data, F::text);
  add(C::corporate1000, "35 bits Corporate 1000", messages, A::data, F::text);
  add(C::h10304, "37 bits H10304", messages, A::data, F::text);
  add(C::h10302, "37 bits H10302", messages, A::data, F::text);
  add(C::longMessage, "Long message", messages, A::data, F::text);
  add(C::wrongParity, "Wrong parity", errors, A::error);
  add(C::bothLow, "Both lines low", errors, A::error);
  add(C::pulseTooShort, "Pulse too short", errors, A::error);
  add(C::pulseTooLong, "Pulse too long", errors, A::error);
  add(C::pulsesTooClose, "Pulses too close", errors, A::error);
  add(C::noPause, "No pause between messages", errors, A::error);
  for (uint32_t count = 1; count <= kMostValueBits; ++count) {
    all.push_back({.id = idOf(C::bitsOfValue) + count,
                   .name = std::format("{} {}", count, count == 1 ? "bit" : "bits"),
                   .format = F::hex,
                   .hexDigits = (count + 3) / 4,
                   .role = A::data,
                   .rows = {messages}});
  }
  return all;
}

void WiegandMessages::take(std::span<const WiegandBit> bits) {
  if (layout_ != WiegandLayout::numbersOnly && key(bits)) return;
  const Format* format = layout_ == WiegandLayout::numbersOnly ? nullptr : formatFor(bits.size(), layout_);
  if (format == nullptr) return number(bits);
  const uint64_t value = numberOf(bits);
  const std::span<const Parity> parities(format->parities.data(), format->parityCount);
  const auto isWrong = [value](const Parity& p) { return (std::popcount(value & p.over) % 2 == 1) != p.odd; };
  const bool fits = std::ranges::none_of(parities, isWrong);
  if (!fits && !isLayoutCertain(*format, layout_)) return number(bits);

  const auto emit = [this, bits](uint32_t first, uint32_t count, uint32_t row, WiegandClass cls, uint64_t shown) {
    out_.emit(bits[first].begin, bits[first + count - 1].end, row, idOf(cls), shown);
  };
  const auto field = [&](uint32_t first, uint32_t count) { return numberOf(bits.subspan(first, count)); };
  for (uint32_t at = 0; at < bits.size(); ++at) {
    for (const Parity& p : parities) {
      if (p.at != at) continue;
      emit(at, 1, NativeWiegand::kRowFields, p.odd ? WiegandClass::oddParity : WiegandClass::evenParity, field(at, 1));
      if (isWrong(p)) emit(at, 1, NativeWiegand::kRowErrors, WiegandClass::wrongParity, 0);
    }
    if (!fits) continue;
    if (format->facilityBits != 0 && at == format->facilityAt) {
      emit(at, format->facilityBits, NativeWiegand::kRowFields, WiegandClass::facilityCode,
           field(at, format->facilityBits));
    }
    if (at == format->cardAt) {
      emit(at, format->cardBits, NativeWiegand::kRowFields, WiegandClass::cardNumber, field(at, format->cardBits));
    }
  }
  if (!fits) return number(bits);

  std::string words = std::format("card {}", display_text::withThousands(field(format->cardAt, format->cardBits)));
  if (format->facilityBits != 0) {
    words = std::format("facility {}, {}",
                        display_text::withThousands(field(format->facilityAt, format->facilityBits)), words);
  }
  text(bits, format->cls, words);
}

bool WiegandMessages::key(std::span<const WiegandBit> bits) {
  if (bits.size() != 4 && bits.size() != 8) return false;
  const uint64_t value = numberOf(bits);
  const uint64_t key = value & 0xF;
  if (key > 11 || (bits.size() == 8 && value >> 4 != (~value & 0xF))) return false;
  const WiegandClass cls = key == 10   ? WiegandClass::keyStar
                           : key == 11 ? WiegandClass::keyHash
                                       : WiegandClass::key;
  out_.emit(bits.front().begin, bits.back().end, NativeWiegand::kRowMessages, idOf(cls), key);
  return true;
}

void WiegandMessages::number(std::span<const WiegandBit> bits) {
  if (bits.size() > kMostValueBits) {
    return text(bits, WiegandClass::longMessage, std::format("{} bits, {}", bits.size(), hexOf(bits)));
  }
  out_.emit(bits.front().begin, bits.back().end, NativeWiegand::kRowMessages,
            idOf(WiegandClass::bitsOfValue) + static_cast<uint32_t>(bits.size()), numberOf(bits));
}

void WiegandMessages::text(std::span<const WiegandBit> bits, WiegandClass cls, std::string_view words) {
  out_.emitBytes(bits.front().begin, bits.back().end, NativeWiegand::kRowMessages, idOf(cls),
                 std::span(reinterpret_cast<const uint8_t*>(words.data()), words.size()));
}

}
