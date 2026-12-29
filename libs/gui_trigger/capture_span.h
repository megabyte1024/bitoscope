/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <string>

#include "translator.h"

namespace bitoscope::gui_trigger {

std::string spanText(uint64_t samples, uint64_t rateMilliHz);

std::string beforeAndAfter(uint64_t samplesBefore, uint64_t samplesAfter, uint64_t rateMilliHz,
                           const i18n::Translator& translator);

}
