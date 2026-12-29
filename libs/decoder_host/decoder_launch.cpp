/*
 * SPDX-License-Identifier: MIT
 */

#include "decoder_launch.h"

#include <utility>

#include "path_text.h"
#include "plugin_process.h"

namespace bitoscope::decoder_host {

std::filesystem::path defaultDecoderDirectory(const std::filesystem::path& executable) {
  return executable.parent_path() / "decoders";
}

std::vector<std::string> defaultDecoderPlugins() { return {"decoders_lowlevel", "decoders_luajit"}; }

std::expected<std::shared_ptr<DecoderPluginClient>, std::string> startDecoderPlugin(
    const std::filesystem::path& executable, std::optional<std::string_view> script_dir,
    ClientOptions options, const std::stop_token& stop) {
  if (script_dir) options.arguments = {"--script-dir", std::string(*script_dir)};
  return DecoderPluginClient::start(executable, std::move(options), stop);
}

std::expected<decode::DecoderRegistry, std::string> decoderRegistryFor(
    std::shared_ptr<DecoderPluginClient> client, PluginDecoderOptions options) {
  decode::DecoderRegistry registry;
  if (auto added = addPluginDecoders(registry, std::move(client), std::move(options)); !added) {
    return std::unexpected(added.error());
  }
  return registry;
}

std::expected<std::vector<std::shared_ptr<DecoderPluginClient>>, std::string> startDecoderPlugins(
    std::span<const std::filesystem::path> executables, std::optional<std::string_view> script_dir,
    ClientOptions options, const std::stop_token& stop) {
  std::vector<std::shared_ptr<DecoderPluginClient>> clients;
  clients.reserve(executables.size());
  for (const std::filesystem::path& executable : executables) {
    auto client = startDecoderPlugin(executable, script_dir, options, stop);
    if (!client) return std::unexpected(client.error());
    clients.push_back(std::move(*client));
  }
  return clients;
}

std::expected<ScriptedStart, std::string> startDecoderPluginsGivingScriptDir(
    std::span<const std::filesystem::path> executables, std::string_view script_dir,
    ClientOptions options, const std::stop_token& stop) {
  ScriptedStart started;
  started.clients.reserve(executables.size());
  for (const std::filesystem::path& executable : executables) {
    auto client = startDecoderPlugin(executable, std::nullopt, options, stop);
    if (!client) return std::unexpected(client.error());
    if ((*client)->info().runsScripts) {
      client->reset();
      client = startDecoderPlugin(executable, script_dir, options, stop);
      if (!client) return std::unexpected(client.error());
      ++started.took_script_dir;
    }
    started.clients.push_back(std::move(*client));
  }
  return started;
}

std::expected<decode::DecoderRegistry, std::string> decoderRegistryFor(
    std::span<const std::shared_ptr<DecoderPluginClient>> clients,
    PluginDecoderOptions options) {
  decode::DecoderRegistry registry;
  for (const auto& client : clients) {
    if (auto added = addPluginDecoders(registry, client, options); !added) {
      return std::unexpected(added.error());
    }
  }
  return registry;
}

std::vector<ListedDecoderPlugin> listDecoderPlugins(const std::filesystem::path& directory,
                                                    const ClientOptions& options,
                                                    const std::stop_token& stop) {
  std::vector<ListedDecoderPlugin> out;
  for (const std::filesystem::path& path : host::listPluginExecutables(directory)) {
    auto client = startDecoderPlugin(path, std::nullopt, options, stop);
    out.push_back({display_text::pathText(path.stem()),
                   client.transform([](const auto& started) { return started->info(); })});
  }
  return out;
}

}
