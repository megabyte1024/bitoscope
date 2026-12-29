/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <exception>
#include <string>

namespace bitoscope::decoder_host {

std::string thrownText(const std::exception& thrown);

}
