/*
 * SPDX-License-Identifier: MIT
 */

#include "decoder_plugins.h"

#include <map>
#include <utility>

#include "decoder_launch.h"
#include "decoder_plugin_set.h"
#include "path_text.h"

namespace bitoscope::gui_decode {

decoder_host::ClientOptions guiClientOptions(const DecodePlacement& placement) {
  decoder_host::ClientOptions options;
  options.placement = placement.work;
  return options;
}

decoder_host::PoolOptions guiPoolOptions(const DecodePlacement& placement) {
  decoder_host::PoolOptions options;
  options.client = guiClientOptions(placement);
  return options;
}

DecoderPlugins registryFromPools(std::vector<StartedPlugin> started, const decoder_host::PluginDecoderOptions& options) {
  DecoderPlugins plugins;
  std::map<std::string, std::string> served_by;
  for (StartedPlugin& plugin : started) {
    if (!plugin.pool) {
      plugins.problems.push_back(pluginNotStartedText(plugin.name, plugin.pool.error()));
      continue;
    }
    const std::shared_ptr<decoder_host::DecoderPluginPool> pool = *plugin.pool;
    bool serves = false;
    for (const ipc::decoder::DecoderInfo& info : pool->info().decoders) {
      if (const auto taken = served_by.find(info.name); taken != served_by.end()) {
        plugins.problems.push_back(decoderIgnoredText(info.name, plugin.name, taken->second));
        continue;
      }
      const decoder_host::PluginName served{pool->name(), pool->info().pluginVersion};
      auto added = plugins.registry.add(info.name, [served, info, options] {
        return std::make_unique<decoder_host::PluginDecoder>(served, info, options);
      });
      if (!added) {
        plugins.problems.push_back(std::move(added.error()));
        continue;
      }
      plugins.programs.add(info.name, pool);
      served_by.emplace(info.name, plugin.name);
      serves = true;
    }
    if (serves) plugins.pools.push_back(pool);
  }
  return plugins;
}

DecoderPlugins startDecoderPlugins(const std::filesystem::path& directory, std::span<const std::string> names,
                                   const DecodePlacement& placement, const decoder_host::PluginDecoderOptions& options) {
  const DecoderPluginSelection selection = selectDecoderPlugins(readDecoderDirectory(directory), names);
  std::vector<StartedPlugin> started;
  started.reserve(selection.executables.size());
  for (const std::filesystem::path& executable : selection.executables) {
    started.push_back({display_text::pathText(executable.stem()),
                       decoder_host::DecoderPluginPool::start(executable, guiPoolOptions(placement))});
  }
  DecoderPlugins plugins = registryFromPools(std::move(started), options);
  plugins.problems.insert(plugins.problems.begin(), selection.problems.begin(), selection.problems.end());
  return plugins;
}

DecoderPlugins startDefaultDecoderPlugins(const std::filesystem::path& gui_executable, const DecodePlacement& placement,
                                          const decoder_host::PluginDecoderOptions& options) {
  const std::vector<std::string> names = decoder_host::defaultDecoderPlugins();
  return startDecoderPlugins(guiDecoderDirectory(gui_executable), names, placement, options);
}

}
