/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "trigger_json.h"
#include "trigger_places.h"

namespace bitoscope::gui_trigger {

enum class ReadSide { AtEdge, AfterEdge, BeforeEdge };

enum class CountedFrom { Pause, StepBefore, EdgesOfLine, LevelOfLine };

bool addStep(trigger_file::TriggerFile& trigger, StepKind kind, std::optional<Lane> line = std::nullopt);
bool insertStep(trigger_file::TriggerFile& trigger, size_t before, StepKind kind,
                std::optional<Lane> line = std::nullopt);
bool removeStep(trigger_file::TriggerFile& trigger, size_t step);
bool moveStep(trigger_file::TriggerFile& trigger, size_t from, size_t to);
bool setKind(trigger_file::TriggerFile& trigger, const StepPlace& place, StepKind kind);
bool addPart(trigger_file::TriggerFile& trigger, size_t step, StepKind kind, std::optional<Lane> line = std::nullopt);
bool removePart(trigger_file::TriggerFile& trigger, size_t step, size_t part);

bool addLine(trigger_file::TriggerFile& trigger, const StepPlace& place, LineRole role,
             std::optional<Lane> line = std::nullopt);
bool removeLine(trigger_file::TriggerFile& trigger, const LinePlace& place);
bool moveLine(trigger_file::TriggerFile& trigger, const LinePlace& from, size_t to);
bool setLine(trigger_file::TriggerFile& trigger, const LinePlace& place, const Lane& line);
bool setLevel(trigger_file::TriggerFile& trigger, const LinePlace& place, trigger_row::Level level);
bool setEdge(trigger_file::TriggerFile& trigger, const LinePlace& place, trigger_row::EdgeKind edge);

bool setTime(trigger_file::TriggerFile& trigger, const StepPlace& place, TimeRole role,
             std::optional<trigger_row::Duration> time);
bool setReadSide(trigger_file::TriggerFile& trigger, const StepPlace& place, ReadSide side);
bool setWidthRule(trigger_file::TriggerFile& trigger, const StepPlace& place, trigger_row::WidthRule rule);
bool setPatternRule(trigger_file::TriggerFile& trigger, const StepPlace& place, trigger_row::PatternRule rule);
bool setCountRule(trigger_file::TriggerFile& trigger, const StepPlace& place, trigger_row::CountRule rule);
bool setCount(trigger_file::TriggerFile& trigger, const StepPlace& place, uint32_t low, uint32_t high);
bool setCountedFrom(trigger_file::TriggerFile& trigger, const StepPlace& place, CountedFrom from);
bool setValue(trigger_file::TriggerFile& trigger, const StepPlace& place, const ValueChoice& choice);
bool setValueRule(trigger_file::TriggerFile& trigger, const StepPlace& place, ValueRule rule);
bool removeValue(trigger_file::TriggerFile& trigger, const StepPlace& place);

bool setLineChannel(trigger_file::TriggerFile& trigger, trigger_row::LineId line, uint32_t channel);
bool followLanes(trigger_file::TriggerFile& trigger, std::span<const std::string> laneNames);

}
