/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cli_exit_codes.h"
#include "decoder_chain.h"
#include "decoder_launch.h"
#include "decoder_plugin_client.h"
#include "decoder_registry.h"
#include "ipc_decoder.h"
#include "plugin_decoder.h"
#include "trigger_decoders.h"

namespace bitoscope::cli {

std::filesystem::path decoderDirectory(std::string_view decoder_dir, const std::filesystem::path& executable);

std::expected<std::filesystem::path, std::string> selectDecoderPluginExecutable(
    const std::filesystem::path& directory, std::string_view requested);

std::expected<std::vector<std::filesystem::path>, std::string> selectDecoderPluginExecutables(
    const std::filesystem::path& directory, std::span<const std::string> names);

std::string defaultSetScriptDirRefusal(std::span<const std::string> names);

std::expected<void, std::string> scriptDirAccepted(std::string_view plugin_name,
                                                   const ipc::decoder::DecoderFacetInfo& info);

struct DecoderChoice {
  std::filesystem::path directory;
  std::string plugin;
  std::optional<std::string> script_dir;
};

class RunDecoders {
 public:
  RunDecoders(DecoderChoice choice, decoder_host::ClientOptions client, decoder_host::PluginDecoderOptions decoder,
              std::stop_token stop = {})
      : choice_(std::move(choice)), client_(std::move(client)), decoder_(std::move(decoder)), stop_(std::move(stop)) {}

  std::expected<const decode::DecoderRegistry*, Refusal> registry();
  std::expected<std::unique_ptr<decoder_host::TriggerDecoders>, Refusal> forTrigger();

 private:
  std::expected<std::vector<std::shared_ptr<decoder_host::DecoderPluginClient>>, Refusal> started();

  DecoderChoice choice_;
  decoder_host::ClientOptions client_;
  decoder_host::PluginDecoderOptions decoder_;
  std::stop_token stop_;
  std::vector<std::filesystem::path> executables_;
  std::vector<std::shared_ptr<decoder_host::DecoderPluginClient>> clients_;
  std::optional<decode::DecoderRegistry> registry_;
};

std::vector<std::string> decoderWindowWarnings(std::span<const decode::ChainInstance> decoders);

std::string describeDecoderPlugin(std::string_view name, const ipc::decoder::DecoderFacetInfo& info,
                                  std::span<const decoder_host::ListedDecoderPlugin> installed);

}
