/*
 * SPDX-License-Identifier: MIT
 */

#include "ring_objects_creation.h"

#include <format>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "numbers_as_text.h"
#include "ring_object_names.h"

namespace bitoscope::bulk_ring {

using display_text::withThousands;

std::expected<SharedMapping, std::string> createSharedMapping(std::string_view name, uint64_t bytes) {
  std::string kept(name);
  const std::wstring object = systemObjectName(name);
  HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                      static_cast<DWORD>(bytes >> 32), static_cast<DWORD>(bytes & 0xFFFFFFFFu),
                                      object.c_str());
  if (section == nullptr) {
    const int error = static_cast<int>(GetLastError());
    return std::unexpected(std::format("cannot create ring \"{}\" of {} bytes: {}", name, withThousands(bytes),
                                       systemErrorText(error)));
  }
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    CloseHandle(section);
    return std::unexpected(std::format("cannot create ring \"{}\": mapping of that name already exists", name));
  }
  void* view = MapViewOfFile(section, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, static_cast<SIZE_T>(bytes));
  if (view == nullptr) {
    const int error = static_cast<int>(GetLastError());
    CloseHandle(section);
    return std::unexpected(std::format("cannot map ring \"{}\" of {} bytes: {}", name, withThousands(bytes),
                                       systemErrorText(error)));
  }
  return SharedMapping(std::move(kept), NameIs::created, view, SharedMapping::Unmap{static_cast<size_t>(bytes), section});
}

std::expected<WakeObject, std::string> createWakeObject(std::string_view ring_name, std::string_view name) {
  std::string kept(name);
  const std::wstring object = systemObjectName(name);
  HANDLE event = CreateEventW(nullptr, FALSE, FALSE, object.c_str());
  if (event == nullptr) {
    const int error = static_cast<int>(GetLastError());
    return std::unexpected(std::format("cannot create wake-up event \"{}\" of ring \"{}\": {}", name, ring_name,
                                       systemErrorText(error)));
  }
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    CloseHandle(event);
    return std::unexpected(std::format("cannot create ring \"{}\": its wake-up event \"{}\" already exists", ring_name,
                                       name));
  }
  return WakeObject(std::move(kept), NameIs::created, event);
}

}
