/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>

namespace bitoscope::trigger_row::words {

using Word = uint64_t;
using Words = std::span<const Word>;
using OutWords = std::span<Word>;

inline constexpr size_t kBlockWords = 32;
inline constexpr uint64_t kNoLimit = ~uint64_t{0};
inline constexpr Word kAll = ~Word{0};

using BlockWords = std::array<Word, kBlockWords>;
inline constexpr BlockWords kNoWords{};
inline constexpr size_t kSmallestPageBytes = 4096;

struct Limits {
  uint64_t least = 1;
  uint64_t most = kNoLimit;
};

inline Word below(unsigned bit) { return bit >= 64 ? kAll : (Word{1} << bit) - 1; }
inline Word beforeFirst(Word marks) { return (marks - 1) & ~marks; }
inline Word fromLast(Word marks) { return marks == 0 ? kAll : kAll << (63 - std::countl_zero(marks)); }
inline Word upToLast(Word marks) { return marks == 0 ? 0 : kAll >> std::countl_zero(marks); }
inline Word atRun(uint64_t base) { return base == 0 ? 1 : 0; }

inline bool noneIn(Words words) {
  Word any = 0;
  for (const Word word : words) any |= word;
  return any == 0;
}

class Waiting {
 public:
  Word step(Word begin, Word end) {
    const Word a = begin | ~end;
    const Word half = a + begin;
    const Word sum = half + carry_;
    carry_ = Word{half < a} | (Word{half == kAll} & carry_);
    return a ^ begin ^ sum;
  }

  bool open() const { return carry_ != 0; }

 private:
  Word carry_ = 0;
};

}
