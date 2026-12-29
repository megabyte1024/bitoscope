/*
 * SPDX-License-Identifier: MIT
 */

#include "color_scheme_state.h"

#include <utility>

namespace bitoscope::gui_linux {

void assumeColorScheme(ColorSchemeState& state, ColorScheme lastTime) {
  if (!state.answered) {
    state.scheme = lastTime;
  }
}

bool applyColorSchemeAnswer(ColorSchemeState& state, ColorScheme answer) {
  state.answered = true;
  return std::exchange(state.scheme, answer) != answer;
}

}
