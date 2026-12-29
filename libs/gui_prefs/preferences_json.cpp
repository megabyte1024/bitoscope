/*
 * SPDX-License-Identifier: MIT
 */

#include "preferences_json.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <climits>
#include <cstdint>
#include <format>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "open_session_files.h"
#include "recent_files.h"
#include "lane_name_width.h"
#include "picker_height.h"
#include "zoom_level.h"

namespace bitoscope::gui_prefs {

namespace {

using nlohmann::json;

constexpr const char* kPercentEncoded = "percentEncoded";

bool isPlain(char c) { return c >= ' ' && c <= '~' && c != '%'; }

std::string percentEncoded(std::string_view text) {
  std::string out;
  for (const char c : text) {
    if (isPlain(c)) {
      out.push_back(c);
    } else {
      out += std::format("%{:02X}", static_cast<unsigned char>(c));
    }
  }
  return out;
}

std::optional<std::string> percentDecoded(std::string_view text) {
  std::string out;
  while (!text.empty()) {
    if (text.front() != '%') {
      out.push_back(text.front());
      text.remove_prefix(1);
      continue;
    }
    unsigned byte = 0;
    if (text.size() < 3 || std::from_chars(text.data() + 1, text.data() + 3, byte, 16).ptr != text.data() + 3) {
      return std::nullopt;
    }
    out.push_back(static_cast<char>(byte));
    text.remove_prefix(3);
  }
  return out;
}

json textJson(const std::string& text) {
  const std::string stored = json(text).dump(-1, ' ', false, json::error_handler_t::replace);
  if (json::parse(stored).get<std::string>() == text) return text;
  return json::object({{kPercentEncoded, percentEncoded(text)}});
}

json textsJson(const std::vector<std::string>& texts) {
  json out = json::array();
  for (const std::string& text : texts) out.push_back(textJson(text));
  return out;
}

std::optional<std::string> textOf(const json& value) {
  if (value.is_string()) return value.get<std::string>();
  if (!value.is_object() || value.size() != 1 || !value.contains(kPercentEncoded)) return std::nullopt;
  const json& encoded = value.at(kPercentEncoded);
  return encoded.is_string() ? percentDecoded(encoded.get_ref<const std::string&>()) : std::nullopt;
}

template <typename Value, std::size_t count>
using Words = std::array<std::pair<Value, std::string_view>, count>;

constexpr Words<ThemeMode, 3> kThemeModes{
    {{ThemeMode::System, "System"}, {ThemeMode::Light, "Light"}, {ThemeMode::Dark, "Dark"}}};
constexpr Words<PropertiesSide, 2> kPropertiesSides{{{PropertiesSide::Left, "Left"}, {PropertiesSide::Right, "Right"}}};
constexpr Words<FontChoice, 2> kFontChoices{
    {{FontChoice::System, "System"}, {FontChoice::GoogleSansFlex, "GoogleSansFlex"}}};
constexpr Words<SignalStyle, 2> kSignalStyles{
    {{SignalStyle::LevelColors, "levelColors"}, {SignalStyle::ChannelColors, "channelColors"}}};
constexpr Words<decode::HexStyle, 3> kHexStyles{{{decode::HexStyle::Bare, "bare"},
                                                 {decode::HexStyle::Prefixed, "prefixed"},
                                                 {decode::HexStyle::Suffixed, "suffixed"}}};
constexpr Words<waveform_view::PinSide, 2> kPinSides{
    {{waveform_view::PinSide::Top, "top"}, {waveform_view::PinSide::Bottom, "bottom"}}};
constexpr Words<UnsavedCapturePolicy, 2> kUnsavedPolicies{
    {{UnsavedCapturePolicy::Ask, "ask"}, {UnsavedCapturePolicy::DontSave, "dontSave"}}};
constexpr Words<gui_session::PropertiesView, 3> kPropertiesViews{{{gui_session::PropertiesView::Device, "device"},
                                                                  {gui_session::PropertiesView::Decoders, "decoders"},
                                                                  {gui_session::PropertiesView::Trigger, "trigger"}}};
constexpr Words<WindowSystem, 4> kWindowSystems{{{WindowSystem::Win32, "win32"},
                                                 {WindowSystem::X11, "x11"},
                                                 {WindowSystem::Wayland, "wayland"},
                                                 {WindowSystem::Cocoa, "cocoa"}}};

template <typename Value, std::size_t count>
std::string wordOf(const Words<Value, count>& words, Value value) {
  return std::string(std::ranges::find(words, value, &std::pair<Value, std::string_view>::first)->second);
}

template <typename Value, std::size_t count>
std::optional<Value> valueOf(const Words<Value, count>& words, std::string_view word) {
  const auto found = std::ranges::find(words, word, &std::pair<Value, std::string_view>::second);
  return found == words.end() ? std::nullopt : std::optional(found->first);
}

class Fields {
 public:
  Fields(const json& object, std::string path, std::vector<std::string>* warnings)
      : object_(object), path_(std::move(path)), warnings_(warnings) {}

  void warn(std::string_view key, std::string_view text) const {
    if (warnings_ != nullptr) warnings_->push_back(std::format("{}{}: {}", path_, key, text));
  }
  bool unreadable(std::string_view key, std::string_view why) const {
    warn(key, std::format("{}, using default instead", why));
    return false;
  }

  const json* find(std::string_view key) const {
    const auto found = object_.find(key);
    return found == object_.end() ? nullptr : &*found;
  }

  bool read(std::string_view key, bool& value) const {
    const json* const stored = find(key);
    if (stored == nullptr) return true;
    if (!stored->is_boolean()) return unreadable(key, "must be boolean");
    value = stored->get<bool>();
    return true;
  }
  bool read(std::string_view key, std::string& value) const {
    const json* const stored = find(key);
    if (stored == nullptr) return true;
    auto text = textOf(*stored);
    if (!text) return unreadable(key, "must be string");
    value = std::move(*text);
    return true;
  }
  template <typename Value, std::size_t count, typename Target>
  bool read(std::string_view key, const Words<Value, count>& words, Target& value) const {
    const json* const stored = find(key);
    if (stored == nullptr) return true;
    if (!stored->is_string()) return unreadable(key, "must be string");
    const auto known = valueOf(words, stored->get_ref<const std::string&>());
    if (!known) return unreadable(key, std::format("unknown value '{}'", stored->get_ref<const std::string&>()));
    value = *known;
    return true;
  }
  std::optional<int64_t> integer(std::string_view key, int64_t least, int64_t most) const {
    const json* const stored = find(key);
    if (stored == nullptr) return std::nullopt;
    const std::optional<int64_t> number = integerOf(*stored);
    if (number && *number >= least && *number <= most) return number;
    unreadable(key, least > 0 ? "must be positive integer in range" : "must be integer in range");
    return std::nullopt;
  }
  template <typename Clamp>
  void readClamped(std::string_view key, int32_t& value, const Clamp& clamp) const {
    const json* const stored = find(key);
    if (stored == nullptr) return;
    const std::optional<int64_t> number = integerOf(*stored);
    if (!number) {
      unreadable(key, "must be integer");
      return;
    }
    value = clamp(*number);
    if (value != *number) warn(key, std::format("{} is out of range or between two steps, using {} instead", *number, value));
  }

  bool needs(std::string_view key) const { return find(key) != nullptr || unreadable(key, "is missing"); }

  std::optional<Fields> table(std::string_view key) const {
    const json* const stored = find(key);
    if (stored == nullptr) return std::nullopt;
    if (!stored->is_object()) {
      unreadable(key, "must be object");
      return std::nullopt;
    }
    return Fields(*stored, std::format("{}{}.", path_, key), warnings_);
  }

  std::optional<std::vector<std::optional<std::string>>> list(std::string_view key) const {
    const json* const stored = find(key);
    if (stored == nullptr) return std::nullopt;
    if (!stored->is_array()) {
      unreadable(key, "must be array of strings");
      return std::nullopt;
    }
    std::vector<std::optional<std::string>> texts;
    for (const json& entry : *stored) texts.push_back(textOf(entry));
    if (!std::ranges::all_of(texts, [](const auto& text) { return text.has_value(); })) {
      warn(key, "entry that is not string is left out");
    }
    return texts;
  }

  const json& object() const { return object_; }

 private:
  static std::optional<int64_t> integerOf(const json& value) {
    if (value.is_number_unsigned()) {
      return static_cast<int64_t>((std::min)(value.get<uint64_t>(), static_cast<uint64_t>(INT64_MAX)));
    }
    return value.is_number_integer() ? std::optional(value.get<int64_t>()) : std::nullopt;
  }

  const json& object_;
  std::string path_;
  std::vector<std::string>* warnings_;
};

void dropWhatNamesNoFile(const Fields& fields, std::string_view key, std::string& path) {
  if (path.empty() || canNameFile(path)) return;
  fields.unreadable(key, "names no file on this system");
  path.clear();
}

std::optional<WindowPlacement> placementOf(const Fields& fields, WindowSystem system) {
  const auto needed = [&fields](std::string_view key, int32_t least) {
    return fields.needs(key) ? fields.integer(key, least, INT32_MAX) : std::nullopt;
  };
  WindowPlacement placement;
  if (fields.find("x") != nullptr || fields.find("y") != nullptr) {
    if (system != WindowSystem::Win32 && system != WindowSystem::X11) {
      fields.unreadable("x", "this window system never reports position");
      return std::nullopt;
    }
    const auto x = needed("x", INT32_MIN);
    const auto y = x ? needed("y", INT32_MIN) : std::nullopt;
    if (!y) return std::nullopt;
    placement.position = WindowPosition{static_cast<int32_t>(*x), static_cast<int32_t>(*y)};
  }
  const auto width = needed("width", 1);
  const auto height = width ? needed("height", 1) : std::nullopt;
  if (!height || !fields.needs("maximized") || !fields.read("maximized", placement.maximized)) return std::nullopt;
  placement.width = static_cast<int32_t>(*width);
  placement.height = static_cast<int32_t>(*height);
  return placement;
}

std::optional<gui_session::DeviceIdentity> deviceIdentityOf(const Fields& fields) {
  gui_session::DeviceIdentity device;
  for (const auto& [key, text] : {std::pair{"driver", &device.driver}, std::pair{"id", &device.id}}) {
    if (!fields.needs(key) || !fields.read(key, *text)) return std::nullopt;
    if (text->empty()) {
      fields.unreadable(key, "must be non-empty string");
      return std::nullopt;
    }
  }
  if (!fields.read("serialNumber", device.serialNumber)) return std::nullopt;
  return device;
}

SessionPanelState sessionPanelStateOf(const Fields& fields) {
  SessionPanelState state;
  for (const auto& [key, flag] : {std::pair{"propertiesOpen", &state.propertiesOpen},
                                  std::pair{"triggerFromFile", &state.triggerFromFile},
                                  std::pair{"timingOpen", &state.timingOpen},
                                  std::pair{"patternGraph", &state.patternGraph}}) {
    fields.read(key, *flag);
  }
  fields.read("propertiesView", kPropertiesViews, state.propertiesView);
  fields.read("lanePinSide", kPinSides, state.lanePinSide);
  for (const auto& [key, size] : {std::pair{"propertiesWidth", &state.propertiesWidth},
                                  std::pair{"timingHeight", &state.timingHeight}}) {
    if (const auto stored = fields.integer(key, 1, INT32_MAX)) *size = static_cast<int32_t>(*stored);
  }
  for (const auto& [key, text] : {std::pair{"device", &state.device},
                                  std::pair{"trigger", &state.trigger},
                                  std::pair{"triggerPath", &state.triggerPath},
                                  std::pair{"triggerFile", &state.triggerFile},
                                  std::pair{"triggerLoaded", &state.triggerLoaded}}) {
    fields.read(key, *text);
  }
  dropWhatNamesNoFile(fields, "triggerPath", state.triggerPath);
  if (const auto identity = fields.table("deviceIdentity")) state.deviceIdentity = deviceIdentityOf(*identity);
  return state;
}

std::vector<std::string> onlyTexts(std::vector<std::optional<std::string>> list) {
  std::vector<std::string> texts;
  for (std::optional<std::string>& entry : list) {
    if (entry) texts.push_back(std::move(*entry));
  }
  return texts;
}

std::optional<std::size_t> selectedPlace(const Fields& fields, const std::vector<std::string>& files) {
  const json* const stored = fields.find("selectedSessionFile");
  if (stored == nullptr) return std::nullopt;
  if (const auto selected = textOf(*stored)) {
    const auto place = std::ranges::find(files, *selected);
    if (place != files.end()) return static_cast<std::size_t>(place - files.begin());
    fields.unreadable("selectedSessionFile", std::format("{} is not among openSessionFiles", *selected));
    return std::nullopt;
  }
  if (files.empty()) {
    fields.unreadable("selectedSessionFile", "must be one of openSessionFiles");
    return std::nullopt;
  }
  const auto place = fields.integer("selectedSessionFile", 0, static_cast<int64_t>(files.size()) - 1);
  return place ? std::optional(static_cast<std::size_t>(*place)) : std::nullopt;
}

std::expected<json, std::string> documentOf(std::string_view text) {
  if (text.empty()) return std::unexpected(std::string("JSON: empty document"));
  const json::parser_callback_t noCallback = nullptr;
  constexpr bool allowExceptions = false;
  json root = json::parse(text, noCallback, allowExceptions);
  if (root.is_discarded()) return std::unexpected(std::string("JSON: malformed document"));
  if (!root.is_object()) return std::unexpected(std::string("JSON: top level is not object"));
  return root;
}

}

std::expected<Preferences, std::string> parsePreferences(std::string_view json, std::vector<std::string>* warnings) {
  const auto document = documentOf(json);
  if (!document) return std::unexpected(document.error());
  const Fields root(*document, "", warnings);
  Preferences prefs;

  if (const auto version = root.integer("formatVersion", 0, INT32_MAX)) {
    prefs.formatVersion = static_cast<int32_t>(*version);
  }
  root.read("themeMode", kThemeModes, prefs.themeMode);
  root.read("propertiesSide", kPropertiesSides, prefs.propertiesSide);
  root.read("fontChoice", kFontChoices, prefs.fontChoice);
  root.read("signalStyle", kSignalStyles, prefs.signalStyle);
  root.read("hexStyle", kHexStyles, prefs.hexStyle);
  root.read("lanePinSide", kPinSides, prefs.lanePinSide);
  root.read("unsavedCapture", kUnsavedPolicies, prefs.unsavedCapture);
  for (const auto& [key, flag] : {std::pair{"fullScreen", &prefs.fullScreen},
                                  std::pair{"reduceIdleFrameRate", &prefs.reduceIdleFrameRate},
                                  std::pair{"systemThemeDark", &prefs.systemThemeDark},
                                  std::pair{"showBits", &prefs.showBits},
                                  std::pair{"showByteValues", &prefs.showByteValues},
                                  std::pair{"showPointerLine", &prefs.showPointerLine},
                                  std::pair{"swapWheelZoomAndScroll", &prefs.swapWheelZoomAndScroll}}) {
    root.read(key, *flag);
  }
  for (const auto& [key, text] : {std::pair{"systemCursorTheme", &prefs.systemCursorTheme},
                                  std::pair{"lastFileFolder", &prefs.lastFileFolder},
                                  std::pair{"language", &prefs.language},
                                  std::pair{"dockingLayout", &prefs.dockingLayout}}) {
    root.read(key, *text);
  }
  dropWhatNamesNoFile(root, "lastFileFolder", prefs.lastFileFolder);
  if (const auto size = root.integer("systemCursorSize", 0, INT64_MAX)) {
    prefs.systemCursorSize = static_cast<uint32_t>((std::min)(*size, int64_t{kSystemCursorSizeMax}));
  }
  if (const auto budget = root.integer("decoderMemoryBudgetMib", 0, INT64_MAX)) {
    prefs.decoderMemoryBudgetMib = static_cast<uint64_t>(*budget);
  }
  root.readClamped("zoomPercent", prefs.zoomPercent, [](int64_t percent) {
    return clampZoomPercent(static_cast<int32_t>(std::clamp(percent, int64_t{INT32_MIN}, int64_t{INT32_MAX})));
  });
  root.readClamped("laneNameWidthCentiEm", prefs.laneNameWidthCentiEm, clampLaneNameWidth);
  root.readClamped("decoderPickerHeightCentiEm", prefs.decoderPickerHeightCentiEm, clampPickerHeightCentiEm);

  if (auto files = root.list("recentFiles")) prefs.recentFiles = normalizedRecentFiles(onlyTexts(std::move(*files)));
  if (const auto files = root.list("openSessionFiles")) {
    OpenSessionFiles read;
    for (const std::optional<std::string>& file : *files) read.files.push_back(file.value_or(""));
    read.selected = selectedPlace(root, read.files);
    prefs.openSessionFiles = normalizedOpenSessionFiles(std::move(read));
  }
  if (auto names = root.list("sessionPanels")) prefs.sessionPanels = onlyTexts(std::move(*names));

  if (const auto placements = root.table("windowPlacements")) {
    for (const auto& [system, key] : kWindowSystems) {
      const auto fields = placements->table(key);
      const auto placement = fields ? placementOf(*fields, system) : std::nullopt;
      if (placement) prefs.windowPlacements[system] = *placement;
    }
  }
  if (const auto panels = root.table("toolPanels")) panels->read("logOpen", prefs.toolPanels.logOpen);
  if (const auto states = root.table("sessionPanelStates")) {
    for (const auto& entry : states->object().items()) {
      const auto fields = states->table(entry.key());
      prefs.sessionPanelStates.emplace(entry.key(), fields ? sessionPanelStateOf(*fields) : SessionPanelState{});
    }
  }
  return prefs;
}

namespace {

json jsonOf(const Preferences& preferences) {
  json root;

  root["formatVersion"] = preferences.formatVersion;
  root["themeMode"] = wordOf(kThemeModes, preferences.themeMode);
  root["propertiesSide"] = wordOf(kPropertiesSides, preferences.propertiesSide);
  root["fullScreen"] = preferences.fullScreen;
  root["reduceIdleFrameRate"] = preferences.reduceIdleFrameRate;
  root["systemThemeDark"] = preferences.systemThemeDark;
  root["systemCursorTheme"] = textJson(preferences.systemCursorTheme);
  root["systemCursorSize"] = preferences.systemCursorSize;
  root["fontChoice"] = wordOf(kFontChoices, preferences.fontChoice);
  root["signalStyle"] = wordOf(kSignalStyles, preferences.signalStyle);
  root["hexStyle"] = wordOf(kHexStyles, preferences.hexStyle);
  root["showBits"] = preferences.showBits;
  root["showByteValues"] = preferences.showByteValues;
  root["showPointerLine"] = preferences.showPointerLine;
  root["swapWheelZoomAndScroll"] = preferences.swapWheelZoomAndScroll;
  root["lanePinSide"] = wordOf(kPinSides, preferences.lanePinSide);
  root["unsavedCapture"] = wordOf(kUnsavedPolicies, preferences.unsavedCapture);
  root["recentFiles"] = textsJson(preferences.recentFiles);
  root["openSessionFiles"] = textsJson(preferences.openSessionFiles.files);
  if (const auto selected = selectedOpenSessionFile(preferences.openSessionFiles)) {
    root["selectedSessionFile"] = textJson(*selected);
  }
  root["lastFileFolder"] = textJson(preferences.lastFileFolder);
  root["language"] = textJson(preferences.language);

  if (!preferences.windowPlacements.empty()) {
    nlohmann::json placements = nlohmann::json::object();
    for (const auto& [system, p] : preferences.windowPlacements) {
      nlohmann::json entry = {{"width", p.width}, {"height", p.height}, {"maximized", p.maximized}};
      if (p.position.has_value()) {
        entry["x"] = p.position->x;
        entry["y"] = p.position->y;
      }
      placements[wordOf(kWindowSystems, system)] = std::move(entry);
    }
    root["windowPlacements"] = std::move(placements);
  }

  root["toolPanels"] = {
      {"logOpen", preferences.toolPanels.logOpen},
  };

  root["sessionPanels"] = textsJson(preferences.sessionPanels);
  nlohmann::json states = nlohmann::json::object();
  for (const auto& [name, state] : preferences.sessionPanelStates) {
    nlohmann::json entry = {
        {"propertiesOpen", state.propertiesOpen},
        {"propertiesView", wordOf(kPropertiesViews, state.propertiesView)},
        {"device", textJson(state.device)}};
    for (const auto& [key, text] : {std::pair{"trigger", &state.trigger},
                                    std::pair{"triggerPath", &state.triggerPath},
                                    std::pair{"triggerFile", &state.triggerFile},
                                    std::pair{"triggerLoaded", &state.triggerLoaded}}) {
      if (!text->empty()) entry[key] = textJson(*text);
    }
    for (const auto& [key, flag] : {std::pair{"triggerFromFile", state.triggerFromFile},
                                    std::pair{"timingOpen", state.timingOpen},
                                    std::pair{"patternGraph", state.patternGraph}}) {
      if (flag) entry[key] = true;
    }
    for (const auto& [key, size] : {std::pair{"propertiesWidth", state.propertiesWidth},
                                    std::pair{"timingHeight", state.timingHeight}}) {
      if (size) entry[key] = *size;
    }
    if (state.lanePinSide.has_value()) {
      entry["lanePinSide"] = wordOf(kPinSides, *state.lanePinSide);
    }
    if (state.deviceIdentity.has_value()) {
      entry["deviceIdentity"] = {{"driver", textJson(state.deviceIdentity->driver)},
                                 {"id", textJson(state.deviceIdentity->id)},
                                 {"serialNumber", textJson(state.deviceIdentity->serialNumber)}};
    }
    states[name] = std::move(entry);
  }
  root["sessionPanelStates"] = std::move(states);
  root["dockingLayout"] = textJson(preferences.dockingLayout);
  root["zoomPercent"] = preferences.zoomPercent;
  root["laneNameWidthCentiEm"] = preferences.laneNameWidthCentiEm;
  root["decoderPickerHeightCentiEm"] = preferences.decoderPickerHeightCentiEm;
  root["decoderMemoryBudgetMib"] = preferences.decoderMemoryBudgetMib;

  return root;
}

std::string textOfDocument(const json& root) { return root.dump(-1, ' ', false, json::error_handler_t::replace); }

json mergedList(const json& before, const json& now, const json& stored) {
  const auto holds = [](const json& list, const json& entry) { return std::ranges::find(list, entry) != list.end(); };
  std::vector<json> merged;
  for (const json& entry : now) {
    const bool takenOutByOther = holds(before, entry) && !holds(stored, entry);
    if (!takenOutByOther) merged.push_back(entry);
  }
  auto place = merged.begin();
  for (const json& entry : stored) {
    const auto known = std::ranges::find(merged, entry);
    if (known != merged.end()) {
      place = known + 1;
    } else if (!holds(before, entry)) {
      place = merged.insert(place, entry) + 1;
    }
  }
  return merged;
}

using Keys = std::vector<std::string_view>;

const std::vector<Keys>& keysOfOneValue() {
  static const std::vector<Keys> together{
      {"trigger", "triggerPath", "triggerFromFile", "triggerFile", "triggerLoaded"},
      {"device", "deviceIdentity"},
      {"x", "y", "width", "height", "maximized"},
  };
  return together;
}

void take(const json& now, json& stored, std::string_view key) {
  if (const auto value = now.find(key); value != now.end()) {
    stored[key] = *value;
  } else {
    stored.erase(key);
  }
}

bool isTable(const json& value) { return value.is_object() && !textOf(value); }

void takeChange(const json& was, const json& value, json& kept);

void takeChanges(const json& before, const json& now, json& stored) {
  std::set<std::string> keys;
  for (const json* side : {&before, &now}) {
    for (const auto& entry : side->items()) keys.insert(entry.key());
  }
  for (const std::string& key : keys) {
    const auto was = before.find(key);
    const auto value = now.find(key);
    if (was != before.end() && value != now.end() && *was == *value) continue;
    const auto together = std::ranges::find_if(keysOfOneValue(), [&key](const Keys& one) { return std::ranges::contains(one, key); });
    if (together != keysOfOneValue().end()) {
      for (const std::string_view one : *together) take(now, stored, one);
    } else if (value == now.end()) {
      stored.erase(key);
    } else {
      takeChange(was == before.end() ? json() : *was, *value, stored[key]);
    }
  }
}

void takeChange(const json& was, const json& value, json& kept) {
  if (value.is_array() && was.is_array() && kept.is_array()) {
    kept = mergedList(was, value, kept);
  } else if (isTable(value) && isTable(kept)) {
    takeChanges(isTable(was) ? was : json::object(), value, kept);
  } else {
    kept = value;
  }
}

}

std::string serializePreferences(const Preferences& preferences) { return textOfDocument(jsonOf(preferences)); }

std::expected<std::string, std::string> withChanges(std::string_view stored, const Preferences& before,
                                                    const Preferences& now) {
  auto document = documentOf(stored);
  if (!document) return std::unexpected(document.error());
  Preferences known = before;
  for (const auto& [name, state] : now.sessionPanelStates) known.sessionPanelStates.try_emplace(name);
  takeChanges(jsonOf(known), jsonOf(now), *document);
  return textOfDocument(*document);
}

}
