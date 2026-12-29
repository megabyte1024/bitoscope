/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "decode_job.h"
#include "decode_ring_producer.h"
#include "decoder_plugin_client.h"
#include "ipc_decoder.h"
#include "item_feed.h"
#include "job_verdict.h"
#include "running_items.h"

namespace bitoscope::decoder_host {

class DecodeJobRun {
 public:
  struct Request {
    const ipc::decoder::JobSetup& setup;
    const DecodeJobOptions& options;
    FeedFunction feed;
    const ItemInputs* inputs = nullptr;
    AnnotationHandler on_annotations;
    ItemHandler on_items;
    SettledHandler on_settled;
  };

  DecodeJobRun(DecoderPluginClient& client, Request request);
  ~DecodeJobRun();
  DecodeJobRun(const DecodeJobRun&) = delete;
  DecodeJobRun& operator=(const DecodeJobRun&) = delete;

  std::expected<JobResult, JobError> run();

 private:
  using Lock = std::unique_lock<std::mutex>;
  using Ready = std::expected<void, JobError>;
  using Clock = std::chrono::steady_clock;

  struct Answered {
    bool nothing_yet = false;
    std::optional<std::string> undecodable;
    std::optional<JobNotes::ItemFailure> failure;
    std::optional<std::string> out_of_memory;
  };

  std::unexpected<JobError> refusal(JobFailure kind, std::string_view message) const;
  Ready prepare();
  Ready makeRing();
  Ready takeInputs();
  void enlist();
  Ready openInputs();
  Ready startDecoder();

  void startFeed();
  void feedRing();
  std::expected<void, FeedError> callFeed();
  void stopFeed();

  template <typename Step>
  void keepThrown(Lock& lock, Step step);
  void superviseUntilOver(Lock& lock);
  void superviseOnce(Lock& lock);
  void takeRequests(const Lock& lock);
  void lookForFailures(const Lock& lock);
  void noteSilence(const Lock& lock);
  void noteUnread(const Lock& lock);
  uint64_t silentMs(const Lock& lock);
  uint64_t nowMs() const;
  void stopDecoder(Lock& lock);
  bool graceIsOver() const;
  void endProgram(Lock& lock);
  void waitForNews(Lock& lock, uint64_t seen);

  bool answerRequests(Lock& lock);
  bool answer(Lock& lock, const std::string& input);
  Answered sendItems(const std::string& input);
  void noteInputEnded();
  bool itemsAreHeld() const;

  void handWaiting(Lock& lock);
  std::optional<std::string> handOn(const DecodeJob::Arrived& arrived);
  std::optional<std::string> handItems(const DecodeJob::Arrived& arrived);
  std::optional<std::string> handAnnotations(const DecodeJob::Arrived& arrived);
  std::optional<std::string> handMarks(const DecodeJob::Arrived& arrived);

  JobFacts factsAtEnd(const Lock& lock) const;
  JobResult resultOf(const JobFacts& facts);

  DecoderPluginClient& client_;
  const Request request_;
  const DecodeJobOptions& options_;
  uint64_t id_ = 0;
  DecodeJob job_;

  std::optional<host::DecodeRingProducer> ring_;
  std::thread feeder_;
  StopFlag stop_{false};

  std::map<std::string, InputItemFeed> inputs_;
  std::vector<RunningItems*> opened_;
  std::vector<std::string> asked_;
  std::map<std::string, Clock::time_point> full_since_;

  uint64_t heard_at_ = 0;
  uint64_t held_back_until_ = 0;
  uint64_t waits_seen_ = 0;
  bool ring_closed_ = false;
  Clock::time_point cancel_sent_;

  JobResult result_;
  uint64_t annotations_taken_ = 0;
  uint64_t items_taken_ = 0;
};

}
