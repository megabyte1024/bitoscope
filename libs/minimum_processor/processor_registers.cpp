/*
 * SPDX-License-Identifier: MIT
 */

#include "processor_registers.h"

#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <cpuid.h>
#endif

namespace bitoscope::minimum_processor {

namespace {

constexpr uint32_t kFeatures = 1;
constexpr uint32_t kExtendedFeatures = 0x80000001;

uint32_t ecxOf(uint32_t leaf) {
#if defined(_MSC_VER)
  int registers[4] = {};
  __cpuid(registers, static_cast<int>(leaf & 0x80000000));
  if (static_cast<uint32_t>(registers[0]) < leaf) return 0;
  __cpuid(registers, static_cast<int>(leaf));
  return static_cast<uint32_t>(registers[2]);
#else
  unsigned int eax = 0;
  unsigned int ebx = 0;
  unsigned int ecx = 0;
  unsigned int edx = 0;
  return __get_cpuid(leaf, &eax, &ebx, &ecx, &edx) != 0 ? ecx : 0;
#endif
}

}

ProcessorRegisters registersOfThisProcessor() { return {ecxOf(kFeatures), ecxOf(kExtendedFeatures)}; }

}
