/*
 * SPDX-License-Identifier: MIT
 */

#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include "cli_drivers.h"
#include "cli_run.h"
#include "console_code_page.h"
#include "display_text_file.h"
#include "last_handler.h"
#include "program_config.h"
#include "shutdown_signal.h"
#include "status_line.h"

namespace {

int runProgram(int argc, char** argv) {
  return bitoscope::console::runWithUtf8Console(bitoscope::console::systemConsoleCodePage(), [&] {
    bitoscope::cli::ShutdownSignal::install();

    const std::vector<std::string_view> args(argv + 1, argv + argc);
    bitoscope::cli::CliEnvironment environment;
    environment.out = &std::cout;
    environment.err = &std::cerr;
    environment.executable = bitoscope::cli::currentExecutable(argc > 0 ? argv[0] : "");
    namespace dtf = bitoscope::display_text_file;
    const std::filesystem::path settings = dtf::settingsDirectory(dtf::systemSettingsFacts());
    for (const std::string& line : dtf::linesToShow(
             dtf::applyAbbreviations({environment.executable.parent_path(), settings, dtf::abbreviationsFromEnvironment()}),
             true)) {
      std::cerr << "bitoscope: " << line << "\n";
    }
    const bitoscope::program_config::ProgramConfig config = bitoscope::program_config::readProgramConfig(settings);
    for (const std::string& problem : config.problems) std::cerr << "bitoscope: " << problem << "\n";
    environment.decoder_memory_limit_mib = config.decoder_memory_limit_mib;
    environment.interrupted = [] { return bitoscope::cli::ShutdownSignal::requested(); };
    environment.clear_interrupt = [] { bitoscope::cli::ShutdownSignal::reset(); };
    environment.stderr_columns = bitoscope::cli::stderrTerminalColumns;
    return bitoscope::cli::runCli(args, environment);
  });
}

}

int main(int argc, char** argv) {
  bitoscope::cli::ShutdownSignal::onGiveUp(&bitoscope::console::Utf8ConsoleOutput::restoreActive);
  return bitoscope::cli::runWithLastHandler([&] { return runProgram(argc, argv); }, stderr);
}
