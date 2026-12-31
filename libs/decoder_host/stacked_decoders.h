/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "attached_ring.h"
#include "decoder_plugin_pool.h"
#include "ipc_decoder.h"
#include "trigger_lines.h"

namespace bitoscope::decoder_host {

struct StackLink {
  std::string input;
  size_t from = 0;
  std::string output;
};

struct StackedDecoder {
  std::shared_ptr<DecoderPluginPool> programs;
  ipc::decoder::JobSetup setup;
  std::vector<uint32_t> rows{};
  std::vector<StackLink> reads{};
  std::string called{};
};

struct StackRequest {
  std::vector<StackedDecoder> decoders;
  uint32_t samples_per_window = 0;
  bulk_ring::Timing timing{};
  std::function<void()> while_taking_in_for_test{};
  std::function<void()> before_thread_start_for_test{};
};

struct StackProblem {
  size_t decoder = 0;
  std::string message;
};

std::optional<StackProblem> problemOf(const StackRequest& request);

std::vector<ipc::decoder::InputBinding> inputsOf(const StackRequest& request, size_t decoder);

TriggerLinesPlan linesOf(const StackRequest& request, size_t decoder);

std::string saidBy(const StackedDecoder& decoder, std::string text);

}
