/*
 * SPDX-License-Identifier: MIT
 */

#include "test_hook.h"

#include <signal.h>
#include <unistd.h>

#include <socket_path.h>
#include <test_socket_server.h>

#include <cstdlib>
#include <format>

namespace bitoscope::gui {

namespace {

std::string noteOfRemoval(gui_test_socket::TestSocketServer& server) {
  const auto armed = server.removeFileOnTerminationSignal();
  if (!armed) {
    return std::format("; socket file stays if signal ends program: {}", armed.error());
  }
  std::string names;
  for (const int signal : *armed) {
    names += std::format(
        "{}{}", names.empty() ? "" : ", ",
        signal == SIGTERM ? "SIGTERM" : signal == SIGINT ? "SIGINT" : signal == SIGHUP ? "SIGHUP" : "?");
  }
  return names.empty() ? std::string("; no termination signal removes socket file (each is handled elsewhere)")
                       : std::format("; socket file removed on {}", names);
}

}

std::optional<std::string> testEnvironment(const char* name) {
  const char* value = std::getenv(name);
  return value != nullptr ? std::optional<std::string>(value) : std::nullopt;
}

std::expected<TestServer, std::string> startTestServer(std::string_view token,
                                                       gui_test_input::CommandChannel& channel) {
  const std::optional<std::string> runtimeDir = testEnvironment("XDG_RUNTIME_DIR");
  const gui_test_input::SocketDirectory directory = gui_test_input::socketDirectory(
    runtimeDir ? std::optional<std::string_view>(*runtimeDir) : std::nullopt, static_cast<std::uint32_t>(geteuid()));
  const auto path = gui_test_input::socketPathForToken(token, directory.path);
  if (!path) {
    return std::unexpected(
      std::format("BITOSCOPE_TEST_INPUT is set but unusable, test hook is off: {}", path.error()));
  }
  if (directory.privateFallback) {
    if (auto made = gui_test_socket::ensurePrivateDirectory(directory.path, geteuid()); !made) {
      return std::unexpected(
        std::format("test hook's socket directory is not usable, test hook is off: {}", made.error()));
    }
  }
  auto server = std::make_shared<gui_test_socket::TestSocketServer>(*path, channel, geteuid());
  if (auto started = server->start(); !started) {
    return std::unexpected(
      std::format("test hook's socket could not be made, test hook is off: {}", started.error()));
  }
  std::string note = std::format("test hook on: {}", *path);
  if (directory.privateFallback) {
    note += " (XDG_RUNTIME_DIR is not set to absolute path: private directory under /tmp is used)";
  }
  if (server->replacedStaleSocket()) {
    note += " (stale socket file of earlier run was removed)";
  }
  note += noteOfRemoval(*server);
  return TestServer{.running = std::move(server), .note = std::move(note)};
}

}
