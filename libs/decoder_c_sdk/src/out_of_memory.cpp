/*
 * SPDX-License-Identifier: MIT
 */

#include "out_of_memory.h"

#include <cstdint>
#include <format>
#include <optional>

#include "numbers_as_text.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <sys/resource.h>
#endif

namespace bitoscope::plugin_c_sdk {

namespace {

std::optional<uint64_t> memoryLimitOfThisProgram() {
#if defined(_WIN32)
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
  if (!QueryInformationJobObject(nullptr, JobObjectExtendedLimitInformation, &limits, sizeof limits, nullptr) ||
      (limits.BasicLimitInformation.LimitFlags & JOB_OBJECT_LIMIT_PROCESS_MEMORY) == 0) {
    return std::nullopt;
  }
  return uint64_t{limits.ProcessMemoryLimit};
#elif defined(__linux__)
  rlimit limit{};
  if (::getrlimit(RLIMIT_DATA, &limit) != 0 || limit.rlim_cur == RLIM_INFINITY) return std::nullopt;
  return uint64_t{limit.rlim_cur};
#else
  return std::nullopt;
#endif
}

}

std::string outOfMemoryText(std::string_view holding) {
  const std::optional<uint64_t> limit = memoryLimitOfThisProgram();
  return std::format("out of memory{}{}{}", holding.empty() ? "" : " for ", holding,
                     limit ? std::format(" (decoder program may take {} MiB)",
                                         display_text::withThousands(*limit / (1024 * 1024)))
                           : std::string());
}

}
