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
#include <stop_token>
#include <string>
#include <vector>

#include "capture_writer.h"
#include "annotation_budget.h"
#include "declared_decoder.h"
#include "decoder.h"
#include "decoder_plugin_client.h"
#include "decoder_plugin_pool.h"
#include "decoder_registry.h"
#include "growing_capture.h"
#include "ipc_decoder.h"
#include "job_watch.h"

namespace bitoscope::decoder_host {

class LentProgram;

struct PluginDecoderOptions {
  DecodeJobOptions job;
  uint64_t min_skip_samples = 4096;
  std::function<void(const StopFlag& stop)> before_feed;
  std::function<void(DecoderPluginClient& client)> on_job_client{};
};

struct PluginName {
  std::string name;
  std::string version;
};

class PluginDecoder final : public decode::DeclaredDecoder {
 public:
  PluginDecoder(std::shared_ptr<DecoderPluginClient> client, ipc::decoder::DecoderInfo info,
                PluginDecoderOptions options = {});
  PluginDecoder(std::shared_ptr<DecoderPluginPool> pool, ipc::decoder::DecoderInfo info,
                PluginDecoderOptions options = {});
  PluginDecoder(PluginName plugin, ipc::decoder::DecoderInfo info, PluginDecoderOptions options = {});

  const DecoderPluginClient& client() const { return *client_; }
  const DecoderPluginPool* pool() const { return pool_.get(); }
  const std::string& pluginName() const { return plugin_.name; }
  const std::string& pluginVersion() const { return plugin_.version; }

  void useProgramsOf(std::shared_ptr<DecoderPluginPool> pool) { pool_ = std::move(pool); }
  void watchJob(const decode::JobWatch& watch) override;

  const std::optional<WindowWarning>& windowWarning() const { return window_warning_; }
  std::optional<std::string> windowWarningText() const;

  ipc::decoder::JobSetup jobSetup(const decode::CaptureFacts& facts, std::vector<std::string> wanted = {}) const;

 protected:
  std::expected<void, std::string> checkCaptureFacts(const decode::CaptureFacts& facts) const override;
  std::expected<void, std::string> askAboutCapture(const decode::CaptureFacts& facts) override;
  std::expected<void, std::string> run(const decode::Reading& reading, decode::AnnotationSink& sink) override;

 private:
  std::expected<FeedFunction, std::string> feedOf(const decode::CaptureSamples& samples,
                                                  const ipc::decoder::JobSetup& setup) const;
  std::vector<std::string> wantedOutputs();
  std::vector<uint32_t> bytesClasses() const;
  std::expected<void, std::string> checkSinkTakesBytes(const decode::AnnotationSink& sink) const;
  ItemHandler itemsOnward();

  std::expected<std::unique_ptr<LentProgram>, std::string> borrowProgram();
  std::expected<SizedJob, JobError> askProgram(LentProgram& program, const decode::CaptureFacts& facts,
                                               const GrowingCapture* growing = nullptr);
  ItemInputs inputsOf(const ipc::decoder::JobSetup& setup);

  std::shared_ptr<DecoderPluginClient> client_;
  std::shared_ptr<DecoderPluginPool> pool_;
  PluginName plugin_;
  PluginDecoderOptions options_;
  std::stop_token end_program_;
  decode::AnnotationMemory* memory_ = nullptr;
  std::function<void(const std::optional<std::string>& refusal)> on_checked_;
  std::optional<WindowWarning> window_warning_;
};

capture::DecoderVersions savedVersionsOf(const decode::Decoder& decoder);

std::expected<void, std::string> addPluginDecoders(decode::DecoderRegistry& registry,
                                                   std::shared_ptr<DecoderPluginClient> client,
                                                   PluginDecoderOptions options = {});
std::expected<void, std::string> addPluginDecoders(decode::DecoderRegistry& registry,
                                                   std::shared_ptr<DecoderPluginPool> pool,
                                                   PluginDecoderOptions options = {});

}
