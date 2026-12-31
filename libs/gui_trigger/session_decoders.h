/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "decoder_registry.h"
#include "saved_triggers.h"
#include "setting_names.h"
#include "translator.h"
#include "trigger_json.h"
#include "trigger_places.h"
#include "vocabulary.h"

namespace bitoscope::gui_trigger {

struct SessionDecoder {
  struct Channel {
    std::string name;
    uint32_t deviceChannel = 0;
    std::string lane;
    bool operator==(const Channel&) const = default;
  };
  struct Read {
    std::string decoder;
    std::string output;
    bool operator==(const Read&) const = default;
  };
  std::string id;
  std::string decoder;
  std::string shown;
  std::vector<Channel> channels;
  std::map<std::string, std::string> options;
  std::vector<std::string> rows;
  std::map<std::string, Read> reads{};
  decode::SettingNames names{};
  bool operator==(const SessionDecoder&) const = default;
};

void describe(SessionDecoder& decoder, const decode::DecoderRegistry& decoders);

trigger_row::RowSpec withoutDefaultOptions(trigger_row::RowSpec row, const decode::DecoderRegistry& decoders);

using DecoderLinks = std::map<std::string, std::string>;

struct DecoderChoice {
  std::string text;
  std::string note;
  std::string tip;
  bool current = false;
  std::optional<size_t> ofSession;
  trigger_row::DecoderId kept = trigger_row::kNoDecoder;
};

std::vector<DecoderChoice> decoderChoices(const trigger_row::RowSpec& row, const StepPlace& place,
                                          const DecoderLinks& links, std::span<const SessionDecoder> session,
                                          std::span<const trigger_items::Vocabulary> vocabularies,
                                          const i18n::Translator& translator);

trigger_row::RowSpec rowOfSession(std::span<const SessionDecoder> session);

bool takeDecoder(trigger_file::TriggerFile& trigger, const StepPlace& place, std::span<const SessionDecoder> session,
                 size_t decoder, DecoderLinks& links);
bool takeFirstDecoder(trigger_file::TriggerFile& trigger, const StepPlace& place, DecoderLinks& links,
                      std::span<const SessionDecoder> session);
bool useDecoder(trigger_file::TriggerFile& trigger, const StepPlace& place, trigger_row::DecoderId decoder,
                std::span<const std::string> rows);

bool followDecoders(trigger_file::TriggerFile& trigger, TriggerHome& home, DecoderLinks& links,
                    std::span<const SessionDecoder> session);

}
