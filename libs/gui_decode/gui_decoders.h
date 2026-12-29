/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "decode_placement.h"
#include "decoder_plugins.h"
#include "decoder_programs.h"
#include "decoder_registry.h"
#include "decoder_runner.h"
#include "decoder_versions.h"
#include "program_config.h"
#include "trigger_decoders.h"

namespace bitoscope::gui_decode {

struct DecoderLogLine {
  enum class Kind { Info, Warning, Error };
  Kind kind = Kind::Info;
  std::string text;
};

struct DecoderCatalog {
  bitoscope::decode::DecoderRegistry registry;
  std::vector<DecoderPluginVersionRow> plugins;
  std::vector<DecoderLogLine> logLines;
  bool complete = false;
};

struct ProgramToStart {
  std::string name;
  std::function<std::expected<std::shared_ptr<decoder_host::DecoderPluginPool>, std::string>(std::stop_token end)> start;
  decoder_host::DecoderPluginPool::ClientFactory startForTrigger{};
  std::function<void()> beforeThreadStartForTest{};
};

struct DecoderStart {
  std::filesystem::path directory;
  DecodePlacement placement;
  std::string placementProblem;
  std::vector<std::string> problems;
  std::vector<ProgramToStart> programs;
};

struct ReadyPrograms {
  std::vector<std::shared_ptr<decoder_host::DecoderPluginPool>> pools;
  DecoderPrograms byDecoder;
  DecodeThreadSetup threadSetup;
  std::shared_ptr<decoder_host::TriggerDecoders> forTrigger;
};

struct ReadyDecoders {
  DecoderCatalog catalog;
  ReadyPrograms programs;
};

struct ProgramWatch {
  std::function<void(std::string_view program)> ended{};
  std::function<void(std::string_view line)> said{};
};

DecoderStart findDecoders(const std::filesystem::path& directory, std::span<const std::string> names,
                          std::expected<DecodePlacement, std::string> placement, const ProgramWatch& watch = {},
                          program_config::ProgramConfig config = {});

DecoderStart findDecodersBesideGui(const std::filesystem::path& gui_directory,
                                   const std::filesystem::path& settings_directory,
                                   const ProgramWatch& watch = {});

ReadyDecoders readyDecoders(const DecoderStart& start, std::vector<StartedPlugin> started);

}
