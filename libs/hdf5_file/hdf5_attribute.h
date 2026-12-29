/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include <hdf5.h>

#include "hdf5_handle.h"

namespace bitoscope::hdf5 {

class AttributesOf {
 public:
  explicit AttributesOf(hid_t object) : object_(object) {}

  template <typename Number>
  std::optional<Number> number(const char* name);
  std::optional<std::string> text(const char* name);

  template <typename Number>
  Number requiredNumber(const char* name);
  std::string requiredText(const char* name);

  void refuse(std::string why);
  const std::optional<std::string>& problem() const { return problem_; }

 private:
  struct Value {
    Handle attribute;
    Handle type;
  };

  std::optional<Value> oneValue(const char* name, H5T_class_t wanted, const char* what);
  void missing(const char* name);

  hid_t object_;
  std::optional<std::string> problem_;
};

}
