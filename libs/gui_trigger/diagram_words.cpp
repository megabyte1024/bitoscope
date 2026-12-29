/*
 * SPDX-License-Identifier: MIT
 */

#include "diagram_words.h"

#include <algorithm>
#include <format>
#include <vector>

#include "trigger_sentence.h"

namespace bitoscope::gui_trigger {

using trigger_sentence::triggerSentence;

namespace {

std::string withoutEndMark(std::string text) {
  if (text.ends_with(',') || text.ends_with('.')) text.pop_back();
  return text;
}

class Words {
 public:
  Words(const Diagram& diagram, const i18n::Translator& translator) : diagram_(diagram), translator_(translator) {}

  std::string help(const std::optional<DiagramAsk>& ask) const {
    if (!ask) return tr("Click line: add edge. Drag edge: change order. Click time: change limit.");
    if (ask->dragged) return tr("Release: apply. Escape: leave as it was.");
    return std::visit([&](const auto& hit) { return helpOn(hit); }, ask->from);
  }

  std::optional<size_t> blockAt(const DiagramHit& hit) const {
    if (const auto* block = std::get_if<BlockHit>(&hit)) return block->block;
    const auto* cell = std::get_if<CellHit>(&hit);
    if (cell == nullptr) return std::nullopt;
    for (size_t i = 0; i < diagram_.blocks.size(); ++i) {
      const DiagramBlock& block = diagram_.blocks[i];
      if (block.column == cell->cell / 2 && std::ranges::contains(block.rows, cell->row)) return i;
    }
    return std::nullopt;
  }

  bool isDrawn(const DiagramHit& hit) const {
    const auto* cell = std::get_if<CellHit>(&hit);
    return cell != nullptr && !cellAt(*cell).demands.empty();
  }

 private:
  const char* tr(const char* text) const { return translator_.tr(text); }
  const DiagramCell& cellAt(const CellHit& hit) const { return diagram_.rows[hit.row].cells[hit.cell]; }

  std::string wholeStep() const { return tr("Click: show card. Drag: change order. Delete: remove step."); }
  std::string helpOn(const StepHit&) const { return wholeStep(); }
  std::string helpOn(const BlockHit&) const { return wholeStep(); }
  std::string helpOn(const NoLimitHit&) const { return tr("Click: set limit."); }

  std::string helpOn(const ArrowHit& hit) const {
    const TimeRole role = diagram_.arrows[hit.arrow].role;
    const bool canGo = role == TimeRole::Within || role == TimeRole::NotBefore || role == TimeRole::Read;
    return canGo ? tr("Click: type time. Delete: remove limit.") : tr("Click: type time.");
  }

  std::string helpOn(const CellHit& hit) const {
    if (blockAt(hit)) return wholeStep();
    const DiagramCell& cell = cellAt(hit);
    if (!cell.items.empty()) return wholeStep();
    if (diagram_.rows[hit.row].decoder) return tr("Click: add decoded step.");
    if (!cell.demands.empty()) {
      const bool edge = hit.cell % 2 != 0 && std::ranges::any_of(cell.demands, [](const Demand& demand) {
                          return isEdge(demand.shape);
                        });
      return edge ? tr("Click: change direction. Drag: change order. Delete: remove.")
                  : tr("Click: change level. Delete: remove.");
    }
    if (diagram_.rows[hit.row].missing) return tr("Click: pick line.");
    const bool low = hit.height == PointerHeight::Bottom;
    if (hit.cell % 2 != 0) {
      return low ? tr("Click: line is low at this step.") : tr("Click: line is high at this step.");
    }
    const size_t gap = hit.cell / 2;
    const bool measured = gap > 0 && gap < diagram_.columns.size() &&
                          diagram_.columns[gap - 1].kind != ColumnKind::Run &&
                          diagram_.columns[gap - 1].kind != ColumnKind::Step;
    if (hit.height == PointerHeight::Middle) {
      return measured ? tr("Step is measured here: draw left or right of it.")
                      : tr("Click: add edge. Drag along line: no edge for some time.");
    }
    if (measured) return low ? tr("Click: line stays low here.") : tr("Click: line stays high here.");
    if (gap == 0 || gap == diagram_.columns.size()) {
      return low ? tr("Drag along line: low pulse.") : tr("Drag along line: high pulse.");
    }
    return low ? tr("Click: line stays low here. Drag along line: low pulse.")
               : tr("Click: line stays high here. Drag along line: high pulse.");
  }

  const Diagram& diagram_;
  const i18n::Translator& translator_;
};

}

std::string diagramHelp(const Diagram& diagram, const std::optional<DiagramAsk>& ask,
                        const i18n::Translator& translator) {
  return Words(diagram, translator).help(ask);
}

std::string diagramTip(const trigger_file::TriggerFile& trigger, const Diagram& diagram, const DiagramAsk& ask,
                       const DiagramPlan& plan, const i18n::Translator& translator,
                       std::span<const trigger_items::Vocabulary> vocabularies) {
  const std::string planned = withoutEndMark(plan.text);
  if (ask.dragged || planned.empty()) return planned;
  if (std::holds_alternative<NoLimitHit>(ask.from)) return translator.format("Any time: {0}", planned);
  const Words words(diagram, translator);
  const std::vector<std::string> sentence = triggerSentence(trigger.row, translator, vocabularies);
  const auto wordsOf = [&](size_t step) {
    return step < sentence.size() ? withoutEndMark(sentence[step]) : std::string();
  };
  if (const auto block = words.blockAt(ask.from)) {
    return std::format("{}\n{}", wordsOf(diagram.blocks[*block].step), planned);
  }
  const bool changes = plan.result == PlanResult::Changes;
  if (!words.isDrawn(ask.from)) return changes ? translator.format("Click: {0}", planned) : planned;
  const auto& cell = std::get<CellHit>(ask.from);
  const std::string now = wordsOf(diagram.rows[cell.row].cells[cell.cell].demands.front().place.step.step);
  if (!changes && now == planned) return now;
  if (!changes) return std::format("{}\n{}", now, planned);
  return translator.format("Now: {0}\nClick: {1}", now, planned);
}

}
