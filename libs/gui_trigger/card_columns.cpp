/*
 * SPDX-License-Identifier: MIT
 */

#include "card_columns.h"

#include <algorithm>

namespace bitoscope::gui_trigger {

namespace {

constexpr float kNumberEm = 2.6f;
constexpr float kRemoveEm = 1.2f;
constexpr float kFewestBesideEm = 13.0f;
constexpr float kFirstShare = 0.58f;
constexpr float kMostFirstEm = 14.0f;
constexpr float kMostSecondEm = 10.0f;

}

CardColumns cardColumns(float cardWidth, float fontSize, float gap) {
  CardColumns columns;
  columns.remove = kRemoveEm * fontSize;
  const float besideNumber = cardWidth - kNumberEm * fontSize - columns.remove - gap;
  columns.stacked = besideNumber < kFewestBesideEm * fontSize;
  if (columns.stacked) {
    columns.left = gap;
    columns.first = cardWidth - 2 * gap - columns.remove;
    columns.second = columns.first;
    return columns;
  }
  columns.left = kNumberEm * fontSize;
  columns.first = (std::min)((besideNumber - gap) * kFirstShare, kMostFirstEm * fontSize);
  columns.second = (std::min)((besideNumber - gap) * (1.0f - kFirstShare), kMostSecondEm * fontSize);
  return columns;
}

}
