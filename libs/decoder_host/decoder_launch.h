/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "decoder_plugin_client.h"
#include "decoder_registry.h"
#include "ipc_decoder.h"
#include "plugin_decoder.h"

namespace bitoscope::decoder_host {

std::filesystem::path defaultDecoderDirectory(const std::filesystem::path& executable);

std::vector<std::string> defaultDecoderPlugins();

std::expected<std::shared_ptr<DecoderPluginClient>, std::string> startDecoderPlugin(
    const std::filesystem::path& executable, std::optional<std::string_view> script_dir,
    ClientOptions options = {}, const std::stop_token& stop = {});

std::expected<std::vector<std::shared_ptr<DecoderPluginClient>>, std::string> startDecoderPlugins(
    std::span<const std::filesystem::path> executables, std::optional<std::string_view> script_dir,
    ClientOptions options = {}, const std::stop_token& stop = {});

struct ScriptedStart {
  std::vector<std::shared_ptr<DecoderPluginClient>> clients;
  size_t took_script_dir = 0;
};

std::expected<ScriptedStart, std::string> startDecoderPluginsGivingScriptDir(
    std::span<const std::filesystem::path> executables, std::string_view script_dir,
    ClientOptions options = {}, const std::stop_token& stop = {});

std::expected<decode::DecoderRegistry, std::string> decoderRegistryFor(
    std::shared_ptr<DecoderPluginClient> client, PluginDecoderOptions options = {});

std::expected<decode::DecoderRegistry, std::string> decoderRegistryFor(
    std::span<const std::shared_ptr<DecoderPluginClient>> clients,
    PluginDecoderOptions options = {});

struct ListedDecoderPlugin {
  std::string name;
  std::expected<ipc::decoder::DecoderFacetInfo, std::string> info;
};

std::vector<ListedDecoderPlugin> listDecoderPlugins(const std::filesystem::path& directory,
                                                    const ClientOptions& options = {},
                                                    const std::stop_token& stop = {});

}
