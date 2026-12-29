/*
 * SPDX-License-Identifier: MIT
 */

#include "item_take.h"

#include <algorithm>
#include <format>
#include <utility>
#include <variant>

#include "from_signal.h"
#include "item_text.h"
#include "numbers_as_text.h"

namespace bitoscope::gui_trigger {

namespace {

using namespace trigger_row;
using trigger_items::ItemEntry;
using trigger_items::Kind;
using trigger_items::Vocabulary;

std::string textOf(const decode::Annotation& item, const Kind& kind, const Vocabulary& vocabulary, uint32_t row) {
  ItemEntry entry;
  if (!kind.name.empty()) entry.kinds = trigger_items::kindsNamed(kind.name, vocabulary);
  if (kind.hasValue) {
    entry.value = {.test = trigger_items::Test::Is, .digits = kind.digits(), .low = item.value};
  }
  std::string text = trigger_items::writeItems({entry}, vocabulary);
  if (const auto read = trigger_items::parseItems(text, vocabulary, row); read && !read->empty()) return text;
  return kind.name.empty() ? std::string("??") : kind.name;
}

}

std::expected<RowSpec, std::string> triggerOnItems(const PickedItems& picked, const Vocabulary& vocabulary) {
  const auto rowNow = std::ranges::find(vocabulary.rows, picked.row, &decode::AnnotationRow::id);
  if (rowNow == vocabulary.rows.end()) return std::unexpected(std::string("decoder has no such row"));
  if (const auto named = trigger_items::rowNamed(vocabulary, rowNow->name); !named) {
    return std::unexpected(named.error());
  }
  if (picked.items.empty()) return std::unexpected(std::string("no item is picked"));

  const auto framing = [&](const decode::Annotation& a) {
    const Kind* kind = vocabulary.kind(a.cls);
    return kind == nullptr || kind->framing;
  };
  std::vector<decode::Annotation> wanted = picked.items;
  if (!std::ranges::all_of(wanted, framing)) std::erase_if(wanted, framing);
  if (wanted.size() > trigger_items::kMostItems) {
    return std::unexpected(std::format("trigger step takes at most {} items; {} are picked", trigger_items::kMostItems,
                                       display_text::withThousands(wanted.size())));
  }

  std::vector<std::string> texts;
  for (const decode::Annotation& item : wanted) {
    const Kind* kind = vocabulary.kind(item.cls);
    if (kind == nullptr) return std::unexpected(std::string("decoder does not say what this item is"));
    texts.push_back(textOf(item, *kind, vocabulary, picked.row));
  }

  RowSpec row;
  const DecoderId decoder = bringDecoder(row, picked.shown, picked.decoder);
  Step step;
  step.kind = PlainStep{DecodedStep{decoder, {.row = rowNow->name, .wanted = std::move(texts)}}};
  row.steps.push_back(std::move(step));
  return row;
}

}
