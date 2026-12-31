/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string>
#include <vector>

namespace bitoscope::gui {

void tooltip(const char* text);

void disabledText(const std::string& text);

bool comboOf(const char* label, int& index, const std::vector<std::string>& items);

void alignButtonsRight(const std::vector<const char*>& labels);

bool buttonIf(bool enabled, const char* label);

bool escapePressed();

bool okPressed();

}
