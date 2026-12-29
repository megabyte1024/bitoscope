/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <exception>
#include <expected>
#include <string>
#include <type_traits>

namespace bitoscope::gui_events {

std::string textOf(const std::exception_ptr& failure);

template <typename Work>
std::invoke_result_t<Work> failureAsError(Work work) {
  try {
    return work();
  } catch (...) {
    return std::unexpected(typename std::invoke_result_t<Work>::error_type{textOf(std::current_exception())});
  }
}

}
