/*
 * SPDX-License-Identifier: MIT
 */

#include "gui_locale.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <span>
#include <system_error>

#include "path_text.h"
#include "whole_file.h"

namespace bitoscope::gui {

using display_text::pathText;

std::vector<std::string> listCatalogs(const std::filesystem::path& localeDir) {
  std::vector<std::string> names;
  std::error_code ec;
  for (const auto& entry : std::filesystem::directory_iterator(localeDir, ec)) {
    if (entry.is_regular_file(ec) && entry.path().extension() == ".mo") {
      names.push_back(pathText(entry.path().stem()));
    }
  }
  std::sort(names.begin(), names.end());
  return names;
}

LoadedLanguage loadLanguage(const std::filesystem::path& localeDir, std::string language) {
  LoadedLanguage loaded;
  if (language.empty() || language == "en") {
    return loaded;
  }
  const std::filesystem::path path = (localeDir / (std::format("{}.mo", language))).make_preferred();
  const auto text = whole_file::wholeTextOrReason(path);
  if (!text) {
    loaded.problem = std::format("Language {} not loaded: {}", language, text.error());
    return loaded;
  }
  auto catalog = i18n::Catalog::parse(std::span(reinterpret_cast<const std::uint8_t*>(text->data()), text->size()));
  if (!catalog) {
    loaded.problem = std::format("Language {} not loaded: {}: {}", language, pathText(path),
                                 catalog.error());
    return loaded;
  }
  loaded.language = std::move(language);
  loaded.catalog = std::make_shared<const i18n::Catalog>(std::move(*catalog));
  return loaded;
}

}
