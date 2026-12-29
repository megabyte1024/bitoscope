/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <dlfcn.h>

namespace bitoscope::gui::linux_platform {

template <typename F>
bool resolve(void* library, const char* name, F& function) {
  function = reinterpret_cast<F>(dlsym(library, name));
  return function != nullptr;
}

}
