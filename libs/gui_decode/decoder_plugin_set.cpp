/*
 * SPDX-License-Identifier: MIT
 */

#include "decoder_plugin_set.h"

#include <format>
#include <system_error>

#include "decoder_launch.h"
#include "path_text.h"
#include "plugin_process.h"

namespace bitoscope::gui_decode {

namespace {

std::string joined(const std::vector<std::string>& names) {
  std::string out;
  for (const std::string& name : names) {
    if (!out.empty()) out += ", ";
    out += name;
  }
  return out;
}

}

std::filesystem::path guiDecoderDirectory(const std::filesystem::path& gui_executable) {
  return decoder_host::defaultDecoderDirectory(gui_executable);
}

DecoderDirectory readDecoderDirectory(const std::filesystem::path& directory) {
  std::error_code ignored;
  DecoderDirectory read;
  read.path = directory;
  read.exists = std::filesystem::is_directory(directory, ignored);
  if (read.exists) read.executables = host::listPluginExecutables(directory);
  return read;
}

DecoderPluginSelection selectDecoderPlugins(const DecoderDirectory& directory, std::span<const std::string> names) {
  DecoderPluginSelection selection;
  const std::string where = display_text::pathText(directory.path);
  if (!directory.exists) {
    selection.problems.push_back(std::format("decoder directory {} does not exist; no decoders are available", where));
    return selection;
  }
  if (directory.executables.empty()) {
    selection.problems.push_back(std::format("no decoder plugins in {}; no decoders are available", where));
    return selection;
  }
  std::vector<std::string> there;
  there.reserve(directory.executables.size());
  for (const std::filesystem::path& executable : directory.executables) {
    there.push_back(display_text::pathText(executable.stem()));
  }
  for (const std::string& name : names) {
    size_t found = there.size();
    for (size_t i = 0; i < there.size(); ++i) {
      if (there[i] == name) found = i;
    }
    if (found == there.size()) {
      selection.problems.push_back(std::format("decoder plugin '{}' is not in {}; its decoders are not available "
                                               "(there: {})", name, where, joined(there)));
    } else {
      selection.executables.push_back(directory.executables[found]);
    }
  }
  return selection;
}

std::string pluginNotStartedText(std::string_view plugin, std::string_view reason) {
  return std::format("decoder plugin '{}' did not start: {}; its decoders are not available", plugin, reason);
}

std::string decoderIgnoredText(std::string_view decoder, std::string_view plugin, std::string_view kept_plugin) {
  return std::format("decoder '{}' of plugin '{}' is ignored: plugin '{}' declares it already", decoder, plugin,
                     kept_plugin);
}

}
