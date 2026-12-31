/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <property_tree_layout.h>

#include <string>
#include <vector>

namespace bitoscope::gui {

gui_format::PropertyTreeColumns propertyColumnsFor(const std::vector<std::string>& labels);

void propertyRowLabel(const char* label, gui_format::PropertyTreeColumns columns, const char* help = nullptr);

}
