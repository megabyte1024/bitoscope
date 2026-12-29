/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>

#include "decoder_chain.h"
#include "decoder_plugin_pool.h"

namespace bitoscope::gui_decode {

class DecoderPrograms {
 public:
  void add(std::string decoder, std::shared_ptr<decoder_host::DecoderPluginPool> pool);
  void lendTo(std::span<bitoscope::decode::ChainInstance> stack) const;

 private:
  std::map<std::string, std::shared_ptr<decoder_host::DecoderPluginPool>, std::less<>> pools_;
};

}
