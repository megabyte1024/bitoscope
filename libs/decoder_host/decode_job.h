/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <deque>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "decoder_plugin_client.h"
#include "ipc_decoder.h"
#include "job_verdict.h"

namespace bitoscope::decoder_host {

struct DecodeJob {
  struct Arrived {
    std::string output;
    std::vector<ipc::decoder::StreamItem> items;
    std::vector<ipc::decoder::Annotation> annotations;
    std::vector<std::vector<uint8_t>> byte_values;
    uint64_t settled = 0;
    uint64_t told = 0;

    uint64_t bytes() const;
  };
  static uint64_t bytesToQueue(const ipc::decoder::DecoderEvent& event);

  DecodeJob(const ipc::decoder::JobSetup& setup, const DecodeJobOptions& job_options,
            const ipc::decoder::DecoderInfo* listed);

  bool hasRoomFor(uint64_t arriving) const;
  void noteUndecodable(std::string why);
  void queue(Arrived arrived, std::string_view what);
  void dropWaiting();
  void leaveOutLate(std::vector<ipc::decoder::Annotation>& batch, std::vector<std::vector<uint8_t>>& values);
  void leaveOutLate(const std::string& output, std::vector<ipc::decoder::StreamItem>& items);

  const DecodeJobOptions& options;
  const std::vector<std::string>& outputs;
  const ipc::decoder::DecoderInfo* const info;
  const bool shows_bytes;
  std::set<std::string> inputs;

  JobNotes notes;
  bool heard = false;
  std::deque<std::string> wanted;
  std::deque<Arrived> waiting;
  uint64_t waiting_bytes = 0;
  std::optional<std::vector<std::vector<uint8_t>>> byte_values;
  uint64_t told = 0;
  bool inputs_over = false;
  bool lines_over = false;
  std::optional<std::string> told_after_end;

 private:
  bool isLate(const ipc::decoder::Annotation& a) const;
  bool isLate(const ipc::decoder::StreamItem& i) const;
  bool showsBytes(uint32_t cls) const;
  template <typename What>
  void noteLate(const What& what);
};

}
