/*
 * SPDX-License-Identifier: MIT
 */

#include "decoder_programs.h"

#include <utility>

#include "plugin_decoder.h"

namespace bitoscope::gui_decode {

void DecoderPrograms::add(std::string decoder, std::shared_ptr<decoder_host::DecoderPluginPool> pool) {
  pools_.insert_or_assign(std::move(decoder), std::move(pool));
}

void DecoderPrograms::lendTo(std::span<bitoscope::decode::ChainInstance> stack) const {
  for (bitoscope::decode::ChainInstance& instance : stack) {
    auto* plugin = dynamic_cast<decoder_host::PluginDecoder*>(instance.decoder.get());
    if (plugin == nullptr) continue;
    const auto found = pools_.find(plugin->info().name);
    if (found != pools_.end()) plugin->useProgramsOf(found->second);
  }
}

}
