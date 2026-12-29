/*
 * SPDX-License-Identifier: MIT
 */

#include "gui_decoders.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <utility>

#include "decoder_launch.h"
#include "decoder_plugin_set.h"
#include "path_text.h"

namespace bitoscope::gui_decode {

namespace {

std::string joined(const std::vector<std::string>& names) {
  std::string out;
  for (const std::string& name : names) {
    if (!out.empty()) out += ", ";
    out += name;
  }
  return out;
}

}

DecoderStart findDecoders(const std::filesystem::path& directory, std::span<const std::string> names,
                          std::expected<DecodePlacement, std::string> placement, const ProgramWatch& watch,
                          program_config::ProgramConfig config) {
  DecoderStart start;
  start.directory = directory;
  if (placement) {
    start.placement = std::move(*placement);
  } else {
    start.placementProblem = std::move(placement.error());
  }
  DecoderPluginSelection selection = selectDecoderPlugins(readDecoderDirectory(directory), names);
  start.problems = std::move(config.problems);
  start.problems.insert(start.problems.end(), std::make_move_iterator(selection.problems.begin()),
                        std::make_move_iterator(selection.problems.end()));
  decoder_host::PoolOptions options = guiPoolOptions(start.placement);
  options.client.on_ended_by_host = watch.ended;
  options.client.on_log = watch.said;
  options.client.memory_limit_mib = config.decoder_memory_limit_mib;
  decoder_host::ClientOptions atNormalPriority = options.client;
  atNormalPriority.placement = {};
  for (const std::filesystem::path& executable : selection.executables) {
    start.programs.push_back({display_text::pathText(executable.stem()),
                              [executable, options](std::stop_token end) {
                                return decoder_host::DecoderPluginPool::start(executable, options, std::move(end));
                              },
                              [executable, atNormalPriority](std::stop_token end) {
                                return decoder_host::DecoderPluginClient::start(executable, atNormalPriority,
                                                                                std::move(end));
                              }});
  }
  return start;
}

DecoderStart findDecodersBesideGui(const std::filesystem::path& gui_directory,
                                   const std::filesystem::path& settings_directory, const ProgramWatch& watch) {
  const std::vector<std::string> names = decoder_host::defaultDecoderPlugins();
  const auto written = program_config::writeMissingProgramConfig(settings_directory);
  program_config::ProgramConfig config = program_config::readProgramConfig(settings_directory);
  if (!written) config.problems.push_back(written.error());
  return findDecoders(gui_directory / "decoders", names, decodePlacementOfThisMachine(), watch, std::move(config));
}

namespace {

std::vector<DecoderLogLine> logLinesOf(const DecoderStart& start, const DecoderPlugins& plugins) {
  std::vector<DecoderLogLine> lines;
  if (!start.placementProblem.empty()) {
    lines.push_back({DecoderLogLine::Kind::Warning, std::format("decoding is not placed on processors: {}",
                                                                start.placementProblem)});
  }
  if (!start.placement.note.empty()) lines.push_back({DecoderLogLine::Kind::Warning, start.placement.note});
  const std::vector<std::string> names = plugins.registry.names();
  const DecoderLogLine::Kind problem = names.empty() ? DecoderLogLine::Kind::Error : DecoderLogLine::Kind::Warning;
  for (const auto* problems : {&start.problems, &plugins.problems}) {
    for (const std::string& text : *problems) lines.push_back({problem, text});
  }
  if (!names.empty()) {
    lines.push_back({DecoderLogLine::Kind::Info,
                     std::format("Decoders in {}: {}", display_text::pathText(start.directory), joined(names))});
  }
  return lines;
}

}

namespace {

std::shared_ptr<decoder_host::TriggerDecoders> decodersForTrigger(const DecoderStart& start,
                                                                  std::span<const StartedPlugin> started) {
  std::vector<std::shared_ptr<decoder_host::DecoderPluginPool>> programs;
  for (const StartedPlugin& plugin : started) {
    if (!plugin.pool) continue;
    const std::shared_ptr<decoder_host::DecoderPluginPool>& lanes = *plugin.pool;
    const auto program = std::ranges::find(start.programs, plugin.name, &ProgramToStart::name);
    const bool ownPrograms = program != start.programs.end() && program->startForTrigger;
    programs.push_back(ownPrograms ? decoder_host::DecoderPluginPool::startingNone(lanes->name(), lanes->info(),
                                                                                   program->startForTrigger)
                                   : lanes);
  }
  return std::make_shared<decoder_host::TriggerDecoders>(std::move(programs));
}

}

ReadyDecoders readyDecoders(const DecoderStart& start, std::vector<StartedPlugin> started) {
  const bool complete = started.size() == start.programs.size();
  std::shared_ptr<decoder_host::TriggerDecoders> forTrigger = decodersForTrigger(start, started);
  DecoderPlugins plugins = registryFromPools(std::move(started));
  ReadyDecoders ready;
  ready.catalog.plugins = decoderPluginVersionRows(plugins.pools);
  if (complete) ready.catalog.logLines = logLinesOf(start, plugins);
  ready.catalog.complete = complete;
  ready.catalog.registry = std::move(plugins.registry);
  ready.programs = {std::move(plugins.pools), std::move(plugins.programs), decodeThreadSetup(start.placement),
                    std::move(forTrigger)};
  return ready;
}

}
