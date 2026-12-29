/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <optional>
#include <stop_token>
#include <string>
#include <string_view>

#include "facet_client.h"

namespace bitoscope::acquisition {

std::string couldNotStartCapture(std::string_view id, std::string_view why);

std::string noCaptureIdMessage();

struct EndedBeforeStart {
  std::string text;
  bool by_stop = false;
};

std::string stoppedBeforeStart();
std::optional<EndedBeforeStart> endedBeforeStart(const std::stop_token& abandon, const std::stop_token& stop);

std::string couldNotSetUpRing(std::string_view id, std::string_view why);

std::string ringNotCreatedMessage();

std::string propertiesNotSet(std::string_view who, const bitoscope::host::PropertiesRefusal& refusal);

std::string mayStillBeRunning(std::string_view id, std::string_view why);
std::string stopNotConfirmed(std::string_view id, std::string_view why);
std::string keptAlthough(std::string_view what);

}
