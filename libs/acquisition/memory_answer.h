/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>

#include "acquisition.h"
#include "capture_allocator.h"
#include "capture_plan.h"
#include "capture_planning.h"
#include "program_words.h"
#include "source_maker.h"
#include "trigger_request.h"

namespace bitoscope::acquisition {

std::optional<std::string> describeUntriggeredMemory(uint64_t samples_floor, const capture::CapturePlan& plan,
                                                     bool taken_as_it_grows = false);

std::expected<std::optional<AcquireWarning>, std::string> answerFromFloor(
    const capture::Reservation& reservation, const std::optional<trigger::TriggerRequest>& trigger, uint64_t trigger_lag,
    bool taken_as_it_grows, const capture::ProgramWords& words);

std::expected<CapturePlanning, std::string> planWithPackersThatFit(const AcquireRequest& request, const SessionRequest& session,
                                                                   const AcquisitionSeams& seams,
                                                                   const trigger_items::SourceNeeds& decoders);

}
