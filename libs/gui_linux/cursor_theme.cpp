/*
 * SPDX-License-Identifier: MIT
 */

#include "cursor_theme.h"

#include <charconv>
#include <limits>

#include "config_text.h"

namespace bitoscope::gui_linux {

namespace {

bool hasListEntry(std::string_view list, std::string_view entry) {
  while (!list.empty()) {
    const std::size_t colon = list.find(':');
    const std::string_view item = list.substr(0, colon);
    if (item == entry) {
      return true;
    }
    if (colon == std::string_view::npos) {
      break;
    }
    list.remove_prefix(colon + 1);
  }
  return false;
}

constexpr int kDefaultCursorSize = 24;

DesktopCursor fromKcminputrc(std::optional<std::string_view> kcminputrc) {
  DesktopCursor out;
  if (kcminputrc) {
    if (std::optional<std::string> theme = kcminputrcCursorTheme(*kcminputrc)) {
      out.theme = std::move(theme);
      out.size = kcminputrcCursorSize(*kcminputrc).value_or(kDefaultCursorSize);
    }
  }
  return out;
}

DesktopCursor fromPortal(std::optional<std::string_view> portalTheme,
                        std::optional<std::uint32_t> portalSize) {
  DesktopCursor out;
  if (portalTheme && !portalTheme->empty()) {
    out.theme = std::string(*portalTheme);
    const bool usable = portalSize && *portalSize > 0 &&
                        *portalSize <= static_cast<std::uint32_t>(std::numeric_limits<int>::max());
    out.size = usable ? static_cast<int>(*portalSize) : kDefaultCursorSize;
  }
  return out;
}

}

bool isKdeDesktop(std::optional<std::string_view> xdgCurrentDesktop) {
  return xdgCurrentDesktop.has_value() && hasListEntry(*xdgCurrentDesktop, "KDE");
}

std::optional<std::string> kcminputrcCursorTheme(std::string_view kcminputrc) {
  const std::optional<std::string_view> theme = kdeConfigValue(kcminputrc, "[Mouse]", "cursorTheme");
  return theme ? std::optional<std::string>(*theme) : std::nullopt;
}

std::optional<int> kcminputrcCursorSize(std::string_view kcminputrc) {
  const std::optional<std::string_view> text = kdeConfigValue(kcminputrc, "[Mouse]", "cursorSize");
  if (!text) {
    return std::nullopt;
  }
  int size = 0;
  const auto [ptr, ec] = std::from_chars(text->data(), text->data() + text->size(), size);
  if (ec != std::errc() || ptr != text->data() + text->size() || size <= 0) {
    return std::nullopt;
  }
  return size;
}

DesktopCursor desktopCursor(std::optional<std::string_view> xdgCurrentDesktop,
                           std::optional<std::string_view> kcminputrc,
                           std::optional<std::string_view> portalTheme,
                           std::optional<std::uint32_t> portalSize) {
  const bool kde = isKdeDesktop(xdgCurrentDesktop);
  if (kde) {
    if (DesktopCursor result = fromKcminputrc(kcminputrc); result.theme) {
      return result;
    }
    return fromPortal(portalTheme, portalSize);
  }
  if (DesktopCursor result = fromPortal(portalTheme, portalSize); result.theme) {
    return result;
  }
  return fromKcminputrc(kcminputrc);
}

}
