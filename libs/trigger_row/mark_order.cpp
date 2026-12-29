/*
 * SPDX-License-Identifier: MIT
 */

#include "mark_order.h"

#include <bit>

namespace bitoscope::trigger_row::words {

namespace {

Word parityUpTo(Word marks) {
  for (unsigned distance = 1; distance < 64; distance *= 2) marks ^= marks << distance;
  return marks;
}

}

Word inOrderOf(Word events, Word marks) {
  Word ordered = 0;
  for (Word left = marks & events; left != 0; left &= left - 1) {
    const Word eventsBefore = events & beforeFirst(left);
    ordered |= Word{1} << std::popcount(eventsBefore);
  }
  return ordered;
}

Word onEvents(Word events, Word ordered) {
  Word marks = 0;
  for (Word left = events; left != 0 && ordered != 0; left &= left - 1, ordered >>= 1) {
    const Word event = left & (0 - left);
    marks |= (ordered & 1) != 0 ? event : 0;
  }
  return marks;
}

Word whereNextIs(Word wanted, Word items) {
  Word reaches = wanted >> 1;
  Word nothingBetween = ~items >> 1;
  for (unsigned distance = 1; distance < 64; distance *= 2) {
    reaches |= nothingBetween & (reaches >> distance);
    nothingBetween &= nothingBetween >> distance;
  }
  return reaches;
}

Word whileAhead(int64_t lead, Word marks, Word others) {
  if (lead >= std::popcount(others)) return marks;
  if (lead + std::popcount(marks) <= 0) return 0;
  const Word both = marks & others;
  Word up = marks ^ both;
  Word down = others ^ both;
  Word anyLowerDigit = 0;
  for (int64_t digits = lead;; digits >>= 1) {
    const Word digit = parityUpTo(up | down) ^ ((digits & 1) != 0 ? kAll : 0);
    const Word carries = up & ~digit;
    const Word borrows = down & digit;
    anyLowerDigit |= digit;
    const bool isSignFromHereOn = carries == up && borrows == down && (digits == 0 || digits == -1);
    if (isSignFromHereOn) return marks & anyLowerDigit & ~digit;
    up = carries;
    down = borrows;
  }
}

}
