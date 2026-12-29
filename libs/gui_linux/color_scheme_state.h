/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "color_scheme.h"

namespace bitoscope::gui_linux {

struct ColorSchemeState {
  ColorScheme scheme = ColorScheme::NoPreference;
  bool answered = false;
};

void assumeColorScheme(ColorSchemeState& state, ColorScheme lastTime);
bool applyColorSchemeAnswer(ColorSchemeState& state, ColorScheme answer);

}
