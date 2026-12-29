/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <concepts>
#include <type_traits>

namespace bitoscope::trigger_row {

template <typename... Fs>
struct Overloaded : Fs... {
  using Fs::operator()...;
};

template <typename T, typename... Kinds>
concept OneOf = (std::same_as<std::remove_const_t<T>, Kinds> || ...);

}
