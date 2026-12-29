/*
 * SPDX-License-Identifier: MIT
 */

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "processor_registers.h"

#if defined(_WIN32)
#include <windows.h>
#endif

namespace bitoscope::minimum_processor {

namespace {

struct Feature {
  const char* name;
  uint32_t ProcessorRegisters::*where;
  uint32_t bit;
};

constexpr Feature kNeeded[]{{"SSE3", &ProcessorRegisters::features, 0},
                            {"SSSE3", &ProcessorRegisters::features, 9},
                            {"CMPXCHG16B", &ProcessorRegisters::features, 13},
                            {"SSE4.1", &ProcessorRegisters::features, 19},
                            {"SSE4.2", &ProcessorRegisters::features, 20},
                            {"POPCNT", &ProcessorRegisters::features, 23},
                            {"LAHF-SAHF", &ProcessorRegisters::extendedFeatures, 0}};

void tell(const char* text) {
  std::fputs(text, stderr);
  std::fflush(stderr);
#if defined(_WIN32)
  if (GetStdHandle(STD_ERROR_HANDLE) == nullptr) MessageBoxA(nullptr, text, "Bitoscope", MB_OK | MB_ICONERROR);
#endif
}

void refuseOlderProcessor() {
  const ProcessorRegisters registers = registersOfThisProcessor();
  char lacking[96] = "";
  for (const Feature& feature : kNeeded) {
    if ((registers.*feature.where >> feature.bit & 1u) != 0) continue;
    const size_t used = std::strlen(lacking);
    std::snprintf(lacking + used, sizeof lacking - used, "%s%s", used == 0 ? "" : ", ", feature.name);
  }
  if (lacking[0] == '\0') return;
  char text[256];
  std::snprintf(text, sizeof text,
                "Bitoscope needs processor of level x86-64-v2 (Intel since 2008, AMD since 2011); this one lacks %s\n",
                lacking);
  tell(text);
  std::_Exit(EXIT_FAILURE);
}

#if defined(_MSC_VER)
#define BITOSCOPE_BEFORE_ALL_OTHERS ".CRT$XCB"
#pragma section(BITOSCOPE_BEFORE_ALL_OTHERS, read)
void __cdecl checkAtStart() { refuseOlderProcessor(); }
#else
constexpr int kBeforeAllOthers = 101;
[[gnu::constructor(kBeforeAllOthers)]] void checkAtStart() { refuseOlderProcessor(); }
#endif

}

#if defined(_MSC_VER)
extern __declspec(allocate(BITOSCOPE_BEFORE_ALL_OTHERS)) void(__cdecl* const kCheckAtStart)() = checkAtStart;
#endif

}
