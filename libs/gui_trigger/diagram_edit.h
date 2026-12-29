/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>

#include "diagram.h"
#include "diagram_time.h"
#include "translator.h"
#include "trigger_edit.h"
#include "trigger_json.h"

namespace bitoscope::gui_trigger {

enum class PointerHeight { Top, Middle, Bottom };

struct CellHit {
  size_t row = 0;
  size_t cell = 0;
  PointerHeight height = PointerHeight::Middle;
  bool operator==(const CellHit&) const = default;
};

struct StepHit {
  size_t step = 0;
  bool operator==(const StepHit&) const = default;
};

struct BlockHit {
  size_t block = 0;
  bool operator==(const BlockHit&) const = default;
};

struct ArrowHit {
  size_t arrow = 0;
  bool operator==(const ArrowHit&) const = default;
};

struct NoLimitHit {
  size_t step = 0;
  bool operator==(const NoLimitHit&) const = default;
};

using DiagramHit = std::variant<CellHit, StepHit, BlockHit, ArrowHit, NoLimitHit>;

enum class PlanResult { Nothing, Changes, Refused };

struct DiagramPlan {
  PlanResult result = PlanResult::Nothing;
  trigger_file::TriggerFile trigger;
  std::optional<size_t> selected;
  std::optional<TimeField> typeNow;
  std::string text;
  bool operator==(const DiagramPlan&) const = default;
};

class DiagramEditor {
 public:
  DiagramEditor(const trigger_file::TriggerFile& trigger, const Diagram& diagram, const i18n::Translator& translator,
                std::span<const trigger_items::Vocabulary> vocabularies = {})
      : trigger_(trigger), diagram_(diagram), translator_(translator), vocabularies_(vocabularies) {}

  DiagramPlan click(const DiagramHit& hit) const;
  DiagramPlan drag(const DiagramHit& from, const DiagramHit& to) const;
  DiagramPlan remove(const DiagramHit& hit) const;
  DiagramPlan type(const TimeField& field, std::string_view text) const;
  DiagramPlan pickLine(size_t row, const Lane& line) const;

 private:
  const trigger_file::TriggerFile& trigger_;
  const Diagram& diagram_;
  const i18n::Translator& translator_;
  std::span<const trigger_items::Vocabulary> vocabularies_;
};

}
