/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <cstdint>
#include <exception>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "decoder_plugin_client.h"
#include "ipc_decoder.h"

namespace bitoscope::host {
struct RequestError;
}

namespace bitoscope::decoder_host {

struct JobNotes {
  struct ItemFailure {
    std::string message;
    bool in_transit = false;
  };

  std::string decoder;
  uint64_t samples_delivered = 0;
  uint64_t annotations_received = 0;
  uint64_t items_received = 0;

  std::exception_ptr thrown;
  std::optional<FeedError> feed_error;
  std::optional<std::string> silence;
  std::optional<std::string> undecodable;
  std::optional<std::string> told_late;
  std::optional<std::string> unread;
  std::optional<ItemFailure> item_failure;
  bool cancelled = false;
  std::optional<std::string> out_of_memory;

  bool stopped_by_host = false;
  std::optional<std::chrono::milliseconds> ended_by_host_after;
  std::optional<ipc::decoder::DecodeEnded> end;
};

struct JobFacts final : JobNotes {
  struct Input {
    std::string name;
    uint64_t items_fed = 0;
    bool ended = false;
  };

  JobFacts() = default;
  explicit JobFacts(JobNotes notes) : JobNotes(std::move(notes)) {}

  std::vector<Input> inputs;
  bool counts_samples = false;
  std::optional<std::string> closed;
};

JobFailure failureOf(const host::RequestError& error);

std::string prefixed(std::string_view decoder, std::string_view message);

bool hostMustStop(const JobNotes& notes);

std::optional<JobError> verdictOf(const JobFacts& facts);

}
