/*
 * SPDX-License-Identifier: MIT
 */

#include "replace_turn.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <format>
#include <string>
#include <utility>

namespace bitoscope::whole_file {

namespace {

constexpr DWORD kLongestWaitMs = 5'000;

std::unexpected<std::error_code> failed(DWORD error) {
  return std::unexpected(std::error_code(static_cast<int>(error), std::system_category()));
}

uint64_t numberOf(std::wstring_view text) {
  uint64_t number = 14'695'981'039'346'656'037u;
  for (const wchar_t c : text) number = (number ^ static_cast<uint64_t>(c)) * 1'099'511'628'211u;
  return number;
}

std::wstring nameFor(const std::filesystem::path& file) {
  std::error_code ignored;
  std::filesystem::path whole = std::filesystem::weakly_canonical(file, ignored);
  if (whole.empty()) whole = file;
  std::wstring text = whole.make_preferred().native();
  CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
  return std::format(L"Local\\bitoscope-replace-{:016x}", numberOf(text));
}

}

std::expected<ReplaceTurn, std::error_code> ReplaceTurn::waitFor(const std::filesystem::path& file) {
  const HANDLE mutex = CreateMutexW(nullptr, FALSE, nameFor(file).c_str());
  if (mutex == nullptr) return failed(GetLastError());
  const DWORD outcome = WaitForSingleObject(mutex, kLongestWaitMs);
  if (outcome == WAIT_OBJECT_0 || outcome == WAIT_ABANDONED) return ReplaceTurn(reinterpret_cast<intptr_t>(mutex));
  const DWORD error = outcome == WAIT_TIMEOUT ? ERROR_SHARING_VIOLATION : GetLastError();
  CloseHandle(mutex);
  return failed(error);
}

ReplaceTurn::ReplaceTurn(ReplaceTurn&& other) noexcept : handle_(std::exchange(other.handle_, kNone)) {}

ReplaceTurn::~ReplaceTurn() {
  if (handle_ == kNone) return;
  const HANDLE mutex = reinterpret_cast<HANDLE>(handle_);
  ReleaseMutex(mutex);
  CloseHandle(mutex);
}

}
