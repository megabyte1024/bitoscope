/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <filesystem>
#include <ostream>

#include "cli_args.h"
#include "decoder_plugin_client.h"
#include "pipe_driver_host.h"
#include "run_stop.h"

namespace bitoscope::cli {

inline constexpr std::chrono::milliseconds kWatchListsAgainEvery{2000};

struct DevicesRun {
  const CliOptions& opts;
  const std::filesystem::path& driver_directory;
  std::ostream& out;
  std::ostream& err;
  RunStop& stop;
};

int listDrivers(host::PipeDriverHost& host, const DevicesRun& run, const std::filesystem::path& decoder_directory,
                const decoder_host::ClientOptions& decoder_client);

int listProperties(host::PipeDriverHost& host, const DevicesRun& run);

int watchDevices(host::PipeDriverHost& host, const DevicesRun& run,
                 std::chrono::milliseconds lists_again_every = kWatchListsAgainEvery);

}
