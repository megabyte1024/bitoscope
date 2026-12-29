/*
 * SPDX-License-Identifier: MIT
 */

#include "test_hook.h"

#include <windows.h>

#include <pipe_name.h>

#include <algorithm>
#include <format>
#include <string_view>

#include "test_pipe_server.h"

namespace bitoscope::gui {

std::optional<std::string> testEnvironment(const char* name) {
  const std::string_view ascii(name);
  const std::wstring wideName(ascii.begin(), ascii.end());
  SetLastError(0);
  const DWORD needed = GetEnvironmentVariableW(wideName.c_str(), nullptr, 0);
  if (needed == 0) {
    return GetLastError() == ERROR_ENVVAR_NOT_FOUND ? std::nullopt : std::optional<std::string>(std::string());
  }
  std::wstring value(needed, L'\0');
  const DWORD length = GetEnvironmentVariableW(wideName.c_str(), value.data(), needed);
  value.resize(length);
  if (value.empty()) {
    return std::string();
  }
  const int bytes = WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0, nullptr,
                                        nullptr);
  std::string out(static_cast<std::size_t>((std::max)(bytes, 0)), '\0');
  WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), out.data(), bytes, nullptr, nullptr);
  return out;
}

std::expected<TestServer, std::string> startTestServer(std::string_view token,
                                                       gui_test_input::CommandChannel& channel) {
  const auto name = gui_test_input::pipeNameForToken(token);
  if (!name) {
    return std::unexpected(
      std::format("BITOSCOPE_TEST_INPUT is set but unusable, test hook is off: {}", name.error()));
  }
  auto server = std::make_shared<win32::TestPipeServer>(*name, channel);
  std::string error;
  if (!server->start(error)) {
    return std::unexpected(std::format("test hook's pipe could not be created, test hook is off: {}", error));
  }
  return TestServer{.running = std::move(server), .note = std::format("test hook on: \\\\.\\pipe\\{}", *name)};
}

}
