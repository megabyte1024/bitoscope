/*
 * SPDX-License-Identifier: MIT
 */

#include "cli_decoder_plugins.h"

#include <algorithm>
#include <format>
#include <span>
#include <utility>

#include "joined_text.h"
#include "path_text.h"
#include "plugin_process.h"
#include "spec_display.h"
#include "typed_path.h"

namespace bitoscope::cli {

using typed_text::pathOf;
using display_text::pathText;
using joined_text::joined;

std::filesystem::path decoderDirectory(std::string_view decoder_dir, const std::filesystem::path& executable) {
  if (!decoder_dir.empty()) return pathOf(decoder_dir);
  return decoder_host::defaultDecoderDirectory(executable);
}

std::expected<std::filesystem::path, std::string> selectDecoderPluginExecutable(
    const std::filesystem::path& directory, std::string_view requested) {
  const std::vector<std::filesystem::path> found = host::listPluginExecutables(directory);
  const std::string where = pathText(directory);
  if (found.empty()) {
    return std::unexpected(std::format("no decoder plugins in {} (give decoder directory with --decoder-dir)", where));
  }
  std::vector<std::string> names;
  names.reserve(found.size());
  for (const std::filesystem::path& path : found) names.push_back(pathText(path.stem()));
  for (size_t i = 0; i < found.size(); ++i) {
    if (names[i] == requested) return found[i];
  }
  return std::unexpected(std::format("no decoder plugin \"{}\" in {}; there: {}", requested, where, joined(names)));
}

std::expected<std::vector<std::filesystem::path>, std::string> selectDecoderPluginExecutables(
    const std::filesystem::path& directory, std::span<const std::string> names) {
  std::vector<std::filesystem::path> executables;
  executables.reserve(names.size());
  for (const std::string& name : names) {
    auto executable = selectDecoderPluginExecutable(directory, name);
    if (!executable) return std::unexpected(executable.error());
    executables.push_back(std::move(*executable));
  }
  return executables;
}

std::string defaultSetScriptDirRefusal(std::span<const std::string> names) {
  std::string plugins;
  for (const std::string& name : names) plugins += std::format("{}{}", plugins.empty() ? "" : " and ", name);
  return std::format("--decoder-script-dir: none of default decoder plugins {} runs scripts; name plugin that does "
                     "with --decoder-plugin", plugins);
}

std::expected<void, std::string> scriptDirAccepted(std::string_view plugin_name,
                                                   const ipc::decoder::DecoderFacetInfo& info) {
  if (info.runsScripts) return {};
  return std::unexpected(std::format("--decoder-script-dir: decoder plugin '{}' runs no scripts (its decoder facet "
                                     "does not say it does, as decoders_luajit's does)", plugin_name));
}

std::expected<const decode::DecoderRegistry*, Refusal> RunDecoders::registry() {
  if (!registry_) {
    auto clients = started();
    if (!clients) return std::unexpected(clients.error());
    auto made = decoder_host::decoderRegistryFor(*clients, decoder_);
    if (!made) return std::unexpected(Refusal{kExitFailed, std::move(made.error())});
    clients_ = std::move(*clients);
    registry_.emplace(std::move(*made));
  }
  return &*registry_;
}

std::expected<std::unique_ptr<decoder_host::TriggerDecoders>, Refusal> RunDecoders::forTrigger() {
  if (const auto made = registry(); !made) return std::unexpected(made.error());
  std::vector<std::shared_ptr<decoder_host::DecoderPluginPool>> programs;
  for (size_t i = 0; i < clients_.size(); ++i) {
    decoder_host::ClientOptions options = client_;
    if (choice_.script_dir && clients_[i]->info().runsScripts) options.arguments = {"--script-dir", *choice_.script_dir};
    programs.push_back(decoder_host::DecoderPluginPool::startingNone(
        clients_[i]->name(), clients_[i]->info(),
        [executable = executables_[i], options = std::move(options)](std::stop_token end_program) {
          return decoder_host::DecoderPluginClient::start(executable, options, std::move(end_program));
        }));
  }
  return std::make_unique<decoder_host::TriggerDecoders>(std::move(programs));
}

std::expected<std::vector<std::shared_ptr<decoder_host::DecoderPluginClient>>, Refusal> RunDecoders::started() {
  const auto refused = [](int code, std::string text) { return std::unexpected(Refusal{code, std::move(text)}); };
  const bool default_set = choice_.plugin.empty();
  const std::vector<std::string> names =
      default_set ? decoder_host::defaultDecoderPlugins() : std::vector<std::string>{choice_.plugin};
  auto executables = selectDecoderPluginExecutables(choice_.directory, names);
  if (!executables) return refused(kExitFailed, executables.error());
  executables_ = *executables;
  if (choice_.script_dir && default_set) {
    auto scripted = decoder_host::startDecoderPluginsGivingScriptDir(*executables, *choice_.script_dir, client_, stop_);
    if (!scripted) return refused(kExitFailed, std::move(scripted.error()));
    if (scripted->took_script_dir == 0) return refused(kExitUsage, defaultSetScriptDirRefusal(names));
    return std::move(scripted->clients);
  }
  if (choice_.script_dir) {
    const auto probe = decoder_host::startDecoderPlugin(executables->front(), std::nullopt, client_, stop_);
    if (!probe) return refused(kExitFailed, probe.error());
    if (const auto accepted = scriptDirAccepted(choice_.plugin, (*probe)->info()); !accepted) {
      return refused(kExitUsage, accepted.error());
    }
  }
  auto clients = decoder_host::startDecoderPlugins(*executables, choice_.script_dir, client_, stop_);
  if (!clients) return refused(kExitFailed, std::move(clients.error()));
  return std::move(*clients);
}

std::vector<std::string> decoderWindowWarnings(std::span<const decode::ChainInstance> decoders) {
  std::vector<std::string> lines;
  for (const decode::ChainInstance& instance : decoders) {
    const auto* plugin_decoder = dynamic_cast<const decoder_host::PluginDecoder*>(instance.decoder.get());
    if (plugin_decoder == nullptr) continue;
    if (const auto warning = plugin_decoder->windowWarningText()) {
      lines.push_back(std::format("-P '{}': {}", instance.spec, *warning));
    }
  }
  return lines;
}

namespace {

std::string nameOfDecoder(std::span<const decoder_host::ListedDecoderPlugin> installed, const std::string& id) {
  for (const decoder_host::ListedDecoderPlugin& plugin : installed) {
    if (!plugin.info) continue;
    const auto found = std::ranges::find(plugin.info->decoders, id, &ipc::decoder::DecoderInfo::name);
    if (found != plugin.info->decoders.end()) return decode::shownName(found->name, found->display);
  }
  return id;
}

}

std::string describeDecoderPlugin(std::string_view name, const ipc::decoder::DecoderFacetInfo& info,
                                  std::span<const decoder_host::ListedDecoderPlugin> installed) {
  std::string text(name);
  if (!info.pluginVersion.empty()) text += std::format(" {}", info.pluginVersion);
  text += ": ";
  if (info.decoders.empty()) return std::format("{}no decoders\n", text);
  text += std::format("{}{}", info.decoders.size(), info.decoders.size() == 1 ? " decoder\n" : " decoders\n");
  const auto shown = [](const std::string& name, const std::string& display) {
    const std::string reads = decode::shownName(name, display);
    return reads == name ? name : std::format("{} ({})", reads, name);
  };
  const auto names = [&shown](const auto& list) {
    std::string joined;
    for (const auto& item : list) joined += std::format("{}{}", joined.empty() ? "" : ", ",
                                                        shown(item.name, item.display));
    return joined;
  };
  for (const ipc::decoder::DecoderInfo& d : info.decoders) {
    text += std::format("  {}", shown(d.name, d.display));
    if (!d.version.empty()) text += std::format(" {}", d.version);
    const std::string channels =
        std::format("{}{}", d.channels.size(), d.channels.size() == 1 ? " channel" : " channels");
    if (!d.inputs.empty()) {
      text += std::format("{}{}", d.inputs.size() == 1 ? ": input " : ": inputs ", names(d.inputs));
      if (!d.channels.empty()) text += std::format(", {}", channels);
    } else {
      text += std::format(": {}", channels);
    }
    text += std::format(", {}{}", d.options.size(), d.options.size() == 1 ? " option" : " options");
    if (!d.outputs.empty()) text += std::format("{}{}", d.outputs.size() == 1 ? ", output " : ", outputs ",
                                                names(d.outputs));
    if (!d.protocols.empty()) {
      std::string designed;
      for (const std::string& id : d.protocols) {
        designed += std::format("{}{}", designed.empty() ? "" : ", ", nameOfDecoder(installed, id));
      }
      text += std::format("; designed for {}", designed);
    }
    text += "\n";
  }
  return text;
}

}
