/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

namespace bitoscope::gui_trigger {

struct CardColumns {
  bool stacked = false;
  float left = 0.0f;
  float first = 0.0f;
  float second = 0.0f;
  float remove = 0.0f;
};

CardColumns cardColumns(float cardWidth, float fontSize, float gap);

}
