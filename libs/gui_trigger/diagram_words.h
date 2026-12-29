/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <optional>
#include <span>
#include <string>

#include "diagram.h"
#include "diagram_edit.h"
#include "diagram_gesture.h"
#include "translator.h"
#include "trigger_json.h"

namespace bitoscope::gui_trigger {

std::string diagramHelp(const Diagram& diagram, const std::optional<DiagramAsk>& ask,
                        const i18n::Translator& translator);

std::string diagramTip(const trigger_file::TriggerFile& trigger, const Diagram& diagram, const DiagramAsk& ask,
                       const DiagramPlan& plan, const i18n::Translator& translator,
                       std::span<const trigger_items::Vocabulary> vocabularies = {});

}
