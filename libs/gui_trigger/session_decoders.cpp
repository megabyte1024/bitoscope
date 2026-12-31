/*
 * SPDX-License-Identifier: MIT
 */

#include "session_decoders.h"

#include <algorithm>
#include <format>
#include <map>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>

#include "asked_text.h"
#include "decoder_stack.h"
#include "edit_row.h"
#include "message_text.h"
#include "step_access.h"
#include "trigger_sentence.h"

namespace bitoscope::gui_trigger {

using namespace trigger_row;
using trigger_sentence::lineName;
using trigger_file::TriggerFile;

namespace {

DecodedStep* decodedIn(RowSpec& row, const StepPlace& place) {
  PlainStep* plain = plainIn(row, place);
  return plain != nullptr ? std::get_if<DecodedStep>(plain) : nullptr;
}

const DecodedStep* decodedAt(const RowSpec& row, const StepPlace& place) {
  const PlainStep* plain = plainAt(row, place);
  return plain != nullptr ? std::get_if<DecodedStep>(plain) : nullptr;
}

template <typename Row, typename Visit>
void forEachDecoded(Row& row, Visit visit) {
  for (auto& step : row.steps) {
    if (auto* plain = std::get_if<PlainStep>(&step.kind)) {
      if (auto* decoded = std::get_if<DecodedStep>(plain)) visit(*decoded);
      continue;
    }
    for (auto& part : std::get<AnyOfStep>(step.kind).parts) {
      if (auto* decoded = std::get_if<DecodedStep>(&part)) visit(*decoded);
    }
  }
}

std::string freeName(const RowSpec& row, const std::string& wanted) {
  std::string name = wanted;
  for (size_t n = 2; std::ranges::contains(row.decoders, name, &RowDecoder::name); ++n) {
    name = std::format("{}-{}", wanted, n);
  }
  return name;
}

std::optional<size_t> placeOf(std::span<const SessionDecoder> session, std::string_view id) {
  const auto found = std::ranges::find(session, id, &SessionDecoder::id);
  if (found == session.end()) return std::nullopt;
  return static_cast<size_t>(found - session.begin());
}

class SessionCopy {
 public:
  SessionCopy(RowSpec& row, DecoderLinks& links, std::span<const SessionDecoder> session)
      : row_(row), links_(links), session_(session), shown_(rowOfSession(session)) {}

  void take(DecodedStep& step, size_t decoder) { step.decoder = copyOf(decoder, {&step, kNoDecoder, step.decoder}); }

  void linkEqualOnes() {
    for (DecoderId id = 0; id < row_.decoders.size(); ++id) {
      const std::string& name = row_.decoders[id].name;
      if (links_.contains(name)) continue;
      std::optional<size_t> equal;
      for (size_t i = 0; i < session_.size(); ++i) {
        if (isEqual(id, i) && (!equal || session_[i].id == name)) equal = i;
      }
      if (equal) links_[name] = session_[*equal].id;
    }
  }

  void follow() {
    for (DecoderId id = 0; id < row_.decoders.size(); ++id) {
      const std::string_view link = linkOf(id);
      const auto decoder = link.empty() ? std::nullopt : placeOf(session_, link);
      if (decoder) copySettings(id, *decoder);
    }
  }

 private:
  struct User {
    const DecodedStep* step = nullptr;
    DecoderId reader = kNoDecoder;
    DecoderId now = kNoDecoder;
  };

  std::string_view linkOf(DecoderId id) const {
    const auto link = links_.find(row_.decoders[id].name);
    return link == links_.end() ? std::string_view() : std::string_view(link->second);
  }

  bool isEqual(DecoderId id, size_t decoder) const {
    return settingsOf(row_, id) == settingsOf(shown_, static_cast<DecoderId>(decoder));
  }

  bool isUsedBesides(DecoderId id, const User& user) const {
    bool used = false;
    forEachDecoded(row_, [&](const DecodedStep& other) {
      used = used || (&other != user.step && other.decoder == id);
    });
    for (DecoderId reader = 0; reader < row_.decoders.size(); ++reader) {
      if (reader == user.reader) continue;
      used = used || std::ranges::any_of(row_.decoders[reader].reads,
                                         [&](const auto& read) { return read.second.decoder == id; });
    }
    return used;
  }

  template <typename Fits>
  std::optional<DecoderId> firstThat(const User& user, Fits fits) const {
    if (user.now < row_.decoders.size() && fits(user.now)) return user.now;
    for (DecoderId id = 0; id < row_.decoders.size(); ++id) {
      if (fits(id)) return id;
    }
    return std::nullopt;
  }

  DecoderId idFor(size_t decoder, const User& user) {
    const SessionDecoder& wanted = session_[decoder];
    if (const auto linked = firstThat(user, [&](DecoderId id) { return linkOf(id) == wanted.id; })) return *linked;
    const auto isFree = [&](DecoderId id) { return linkOf(id).empty(); };
    if (const auto equal = firstThat(user, [&](DecoderId id) { return isFree(id) && isEqual(id, decoder); })) {
      return *equal;
    }
    const auto named = firstThat(user, [&](DecoderId id) {
      const RowDecoder& used = row_.decoders[id];
      return isFree(id) && used.name == wanted.id && used.decoder == wanted.decoder && !isUsedBesides(id, user);
    });
    if (named) return *named;
    row_.decoders.push_back({freeName(row_, wanted.id), wanted.decoder});
    return static_cast<DecoderId>(row_.decoders.size() - 1);
  }

  DecoderId copyOf(size_t decoder, const User& user) {
    const DecoderId id = idFor(decoder, user);
    links_[row_.decoders[id].name] = session_[decoder].id;
    copySettings(id, decoder);
    return id;
  }

  void copySettings(DecoderId id, size_t decoder) {
    if (isEqual(id, decoder) || std::ranges::contains(open_, decoder)) return;
    const SessionDecoder& from = session_[decoder];
    std::vector<DecoderLine> lines;
    for (const SessionDecoder::Channel& channel : from.channels) {
      const auto line = lineOn(row_, Lane{channel.deviceChannel, channel.lane});
      if (line) lines.push_back({channel.name, *line});
    }
    row_.decoders[id].decoder = from.decoder;
    row_.decoders[id].options = from.options;
    if (!std::ranges::is_permutation(row_.decoders[id].lines, lines)) row_.decoders[id].lines = std::move(lines);
    open_.push_back(decoder);
    std::map<std::string, ReadOutput> reads;
    for (const auto& [input, read] : from.reads) {
      const auto now = row_.decoders[id].reads.find(input);
      const std::optional<ReadOutput> copied =
          now == row_.decoders[id].reads.end() ? std::nullopt : std::optional(now->second);
      const auto below = placeOf(session_, read.decoder);
      if (!below) {
        if (copied) reads[input] = *copied;
      } else if (!std::ranges::contains(open_, *below)) {
        reads[input] = {copyOf(*below, {nullptr, id, copied ? copied->decoder : kNoDecoder}), read.output};
      }
    }
    open_.pop_back();
    row_.decoders[id].reads = std::move(reads);
  }

  RowSpec& row_;
  DecoderLinks& links_;
  std::span<const SessionDecoder> session_;
  const RowSpec shown_;
  std::vector<size_t> open_;
};

void chooseRow(DecodedStep& step, std::span<const std::string> rows) {
  const auto same = [&](const std::string& row) { return trigger_items::sameName(row, step.items.row); };
  if (!rows.empty() && std::ranges::none_of(rows, same)) step.items.row = rows.front();
}

void dropUnused(RowSpec& row) {
  std::vector<DecoderId> newIds(row.decoders.size(), kNoDecoder);
  for (const DecoderId id : decodersUsed(row)) newIds[id] = 0;
  std::vector<RowDecoder> used;
  for (size_t i = 0; i < newIds.size(); ++i) {
    if (newIds[i] == kNoDecoder) continue;
    newIds[i] = static_cast<DecoderId>(used.size());
    used.push_back(std::move(row.decoders[i]));
  }
  row.decoders = std::move(used);
  const auto move = [&](DecoderId& id) {
    if (id < newIds.size()) id = newIds[id];
  };
  for (RowDecoder& decoder : row.decoders) {
    for (auto& [input, read] : decoder.reads) move(read.decoder);
  }
  forEachDecoded(row, [&](DecodedStep& step) { move(step.decoder); });
}

const SessionDecoder* linkedTo(const std::string& name, const DecoderLinks& links,
                               std::span<const SessionDecoder> session) {
  const auto link = links.find(name);
  if (link == links.end()) return nullptr;
  const auto found = std::ranges::find(session, link->second, &SessionDecoder::id);
  return found == session.end() ? nullptr : &*found;
}

std::string settingsText(std::span<const std::pair<std::string, std::string>> settings) {
  std::string text;
  for (const auto& [name, value] : settings) text += std::format("{}{}: {}", text.empty() ? "" : ", ", name, value);
  return text;
}

using Settings = std::vector<std::pair<std::string, std::string>>;

void addOptions(Settings& settings, const std::map<std::string, std::string>& options,
                const decode::SettingNames& names) {
  for (const auto& [name, value] : options) settings.emplace_back(names.name(name), names.value(name, value));
}

void dropDefaults(std::map<std::string, std::string>& options, const decode::Decoder& made) {
  for (const decode::OptionSpec& spec : made.options()) {
    const auto chosen = options.find(spec.name);
    if (chosen != options.end() && chosen->second == spec.default_value) options.erase(chosen);
  }
}

}

void describe(SessionDecoder& decoder, const decode::DecoderRegistry& decoders) {
  decoder.rows.clear();
  const auto made = decoders.create(decoder.decoder);
  if (!made) return;
  dropDefaults(decoder.options, **made);
  trigger_items::Vocabulary vocabulary = trigger_items::vocabularyOf(**made);
  std::vector<std::string> bound;
  for (const SessionDecoder::Channel& channel : decoder.channels) bound.push_back(channel.name);
  trigger_items::leaveOutUnbound(vocabulary, bound, decoder.id);
  const bool noDataLine = std::ranges::none_of(vocabulary.rows, [&](const decode::AnnotationRow& row) {
    return !row.requires_channel.empty() && std::ranges::find(bound, row.requires_channel) != bound.end();
  });
  if (noDataLine) vocabulary.unbound.clear();
  decoder.rows = rowsOf(vocabulary);
  decoder.names = std::move(vocabulary.settings);
}

RowSpec withoutDefaultOptions(RowSpec row, const decode::DecoderRegistry& decoders) {
  for (RowDecoder& decoder : row.decoders) {
    if (decoder.options.empty()) continue;
    if (const auto made = decoders.create(decoder.decoder)) dropDefaults(decoder.options, **made);
  }
  return row;
}

std::vector<DecoderChoice> decoderChoices(const RowSpec& row, const StepPlace& place, const DecoderLinks& links,
                                          std::span<const SessionDecoder> session,
                                          std::span<const trigger_items::Vocabulary> vocabularies,
                                          const i18n::Translator& translator) {
  const auto tr = [&](const char* text) { return translator.tr(text); };
  const DecodedStep* step = decodedAt(row, place);
  const RowDecoder* used =
      step != nullptr && step->decoder < row.decoders.size() ? &row.decoders[step->decoder] : nullptr;
  const SessionDecoder* current = used != nullptr ? linkedTo(used->name, links, session) : nullptr;
  std::vector<DecoderChoice> choices;
  for (size_t i = 0; i < session.size(); ++i) {
    const SessionDecoder& decoder = session[i];
    Settings settings;
    for (const SessionDecoder::Channel& channel : decoder.channels) {
      settings.emplace_back(decoder.names.name(channel.name), channel.lane);
    }
    for (const auto& [input, read] : decoder.reads) {
      settings.emplace_back(decoder.names.name(input), std::format("{}.{}", read.decoder, read.output));
    }
    addOptions(settings, decoder.options, decoder.names);
    choices.push_back({decoder.shown, {}, settingsText(settings), &decoder == current, i, kNoDecoder});
  }
  for (size_t i = 0; i < row.decoders.size(); ++i) {
    const RowDecoder& kept = row.decoders[i];
    if (linkedTo(kept.name, links, session) != nullptr) continue;
    const decode::SettingNames names = i < vocabularies.size() ? vocabularies[i].settings : decode::SettingNames();
    Settings settings;
    for (const DecoderLine& line : kept.lines) {
      settings.emplace_back(trigger_file::shownText(names.name(line.channel)), lineName(row, line.line));
    }
    for (const auto& [input, read] : kept.reads) {
      const std::string below = read.decoder < row.decoders.size() ? row.decoders[read.decoder].name : std::string();
      settings.emplace_back(trigger_file::shownText(names.name(input)),
                            std::format("{}.{}", trigger_file::shownText(below), trigger_file::shownText(read.output)));
    }
    addOptions(settings, kept.options, names);
    const auto id = static_cast<DecoderId>(i);
    const bool described = i < vocabularies.size() && !vocabularies[i].decoder.empty();
    const std::string kind = described ? vocabularies[i].decoder : trigger_file::shownText(kept.decoder);
    const std::string name = trigger_items::sameName(kept.name, kept.decoder)
                                 ? kind
                                 : std::format("{} ({})", kind, trigger_file::shownText(kept.name));
    choices.push_back({name, tr("kept in trigger"), settingsText(settings), &kept == used,
                       std::nullopt, id});
  }
  return choices;
}

RowSpec rowOfSession(std::span<const SessionDecoder> session) {
  RowSpec row;
  for (const SessionDecoder& decoder : session) {
    RowDecoder made{.name = decoder.id, .decoder = decoder.decoder, .options = decoder.options};
    for (const SessionDecoder::Channel& channel : decoder.channels) {
      const auto line = lineOn(row, Lane{channel.deviceChannel, channel.lane});
      if (line) made.lines.push_back({channel.name, *line});
    }
    for (const auto& [input, read] : decoder.reads) {
      const auto below = placeOf(session, read.decoder);
      made.reads[input] = {below ? static_cast<DecoderId>(*below) : kNoDecoder, read.output};
    }
    row.decoders.push_back(std::move(made));
  }
  return row;
}

bool takeDecoder(TriggerFile& trigger, const StepPlace& place, std::span<const SessionDecoder> session, size_t decoder,
                 DecoderLinks& links) {
  return editRow(trigger, [&](RowSpec& row) {
    DecodedStep* step = decodedIn(row, place);
    if (step == nullptr) return false;
    SessionCopy(row, links, session).take(*step, decoder);
    chooseRow(*step, session[decoder].rows);
    return true;
  });
}

bool takeFirstDecoder(TriggerFile& trigger, const StepPlace& place, DecoderLinks& links,
                      std::span<const SessionDecoder> session) {
  const DecodedStep* step = decodedAt(trigger.row, place);
  if (step == nullptr || step->decoder != kNoDecoder) return false;
  for (size_t before = (std::min)(place.step, trigger.row.steps.size()); before-- > 0;) {
    const DecodedStep* other = decodedAt(trigger.row, {before});
    if (other == nullptr || other->decoder == kNoDecoder) continue;
    return editRow(trigger, [&](RowSpec& row) {
      DecodedStep* own = decodedIn(row, place);
      own->decoder = other->decoder;
      if (own->items.row.empty()) own->items.row = other->items.row;
      return true;
    });
  }
  return !session.empty() && takeDecoder(trigger, place, session, 0, links);
}

bool useDecoder(TriggerFile& trigger, const StepPlace& place, DecoderId decoder, std::span<const std::string> rows) {
  return editRow(trigger, [&](RowSpec& row) {
    DecodedStep* step = decodedIn(row, place);
    if (step == nullptr || decoder >= row.decoders.size()) return false;
    step->decoder = decoder;
    chooseRow(*step, rows);
    return true;
  });
}

bool followDecoders(TriggerFile& trigger, TriggerHome& home, DecoderLinks& links,
                    std::span<const SessionDecoder> session) {
  if (home.fromFile) {
    links.clear();
    return false;
  }
  std::erase_if(links, [&](const auto& link) {
    return !std::ranges::contains(session, link.second, &SessionDecoder::id);
  });
  const auto follow = [&](TriggerFile& followed) {
    return editRow(followed, [&](RowSpec& row) {
      dropUnused(row);
      SessionCopy copy(row, links, session);
      copy.linkEqualOnes();
      copy.follow();
      dropUnused(row);
      return true;
    });
  };
  if (home.loaded) follow(*home.loaded);
  return follow(trigger);
}

}
