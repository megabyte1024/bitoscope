/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stop_token>

#include "decoder_plugin_client.h"
#include "decoder_plugin_pool.h"

namespace bitoscope::decoder_host {

class LentProgram {
 public:
  LentProgram(DecoderPluginClient& client, DecoderPluginPool::Lease lease, std::stop_token end_program);
  LentProgram(const LentProgram&) = delete;
  LentProgram& operator=(const LentProgram&) = delete;

  DecoderPluginClient& client() { return client_; }
  void didNotAnswer();

 private:
  struct End {
    DecoderPluginClient* client;
    void operator()() const { client->endProgram(); }
  };
  DecoderPluginClient& client_;
  DecoderPluginPool::Lease lease_;
  std::stop_callback<End> ends_;
};

}
