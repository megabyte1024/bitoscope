/*
 * SPDX-License-Identifier: MIT
 */

#include "cli_check_driver.h"

#include <string>
#include <system_error>
#include <vector>

#include "capture_check.h"
#include "cli_exit_codes.h"
#include "driver_conformance.h"
#include "path_text.h"

namespace bitoscope::cli {

int checkDriver(const std::filesystem::path& driver, std::ostream& out, std::ostream& err, RunStop& stop,
                std::optional<uint64_t> inactivity_timeout_ms_for_test) {
  namespace dc = driver_conformance;
  std::error_code error;
  if (!std::filesystem::is_regular_file(driver, error)) {
    err << "bitoscope_cli: no driver executable at " << display_text::pathText(driver) << std::endl;
    return kExitFailed;
  }
  const std::filesystem::path executable = std::filesystem::absolute(driver, error);
  const auto quiet = [](std::string_view) {};
  const auto interrupted = [&] {
    err << "bitoscope_cli: " << stop.reason() << std::endl;
    return kExitFailed;
  };
  out << "checking driver " << display_text::pathText(driver) << std::endl;

  dc::ConformanceOptions lifecycle;
  lifecycle.driver = executable;
  lifecycle.onDriverStderr = quiet;
  lifecycle.end = stop.token();
  std::vector<dc::RuleResult> results = dc::runConformance(lifecycle);
  if (stop.requested()) return interrupted();
  for (const dc::RuleResult& result : results) out << dc::resultLine(result) << std::endl;

  dc::CaptureCheckOptions capture;
  capture.driver = executable;
  capture.onDriverStderr = quiet;
  capture.inactivityTimeoutMsForTest = inactivity_timeout_ms_for_test;
  capture.end = stop.token();
  const dc::CaptureCheck captured = dc::runCaptureRules(capture);
  if (stop.requested()) return interrupted();
  if (!captured.target.empty()) out << captured.target << std::endl;
  for (const dc::RuleResult& result : captured.results) out << dc::resultLine(result, dc::captureRules()) << std::endl;

  results.insert(results.end(), captured.results.begin(), captured.results.end());
  out << "driver " << dc::summaryLine(results) << std::endl;
  return dc::conforms(results) ? kExitComplete : kExitFailed;
}

}
