/*
 * SPDX-License-Identifier: MIT
 */

#include "failure_as_error.h"

#include <new>

namespace bitoscope::gui_events {

std::string textOf(const std::exception_ptr& failure) {
  try {
    std::rethrow_exception(failure);
  } catch (const std::bad_alloc&) {
    return "not enough memory";
  } catch (const std::exception& error) {
    return error.what();
  } catch (...) {
    return "unknown error";
  }
}

}
