/*
 * SPDX-License-Identifier: MIT
 */

#include "heap_trim.h"

#include <cstdlib>

#if defined(__GLIBC__)
#include <malloc.h>
#endif

namespace bitoscope::heap {

void giveFreeHeapBack() {
#if defined(__GLIBC__)
  malloc_trim(0);
#endif
}

}
