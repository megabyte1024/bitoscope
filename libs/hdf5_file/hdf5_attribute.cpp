/*
 * SPDX-License-Identifier: MIT
 */

#include "hdf5_attribute.h"

#include <cstddef>
#include <format>
#include <utility>

namespace bitoscope::hdf5 {

namespace {

constexpr const char* kNumber = "whole number";
constexpr const char* kText = "text of fixed length";

hid_t nativeType(uint8_t) { return H5T_NATIVE_UINT8; }
hid_t nativeType(uint32_t) { return H5T_NATIVE_UINT32; }
hid_t nativeType(uint64_t) { return H5T_NATIVE_UINT64; }
hid_t nativeType(int64_t) { return H5T_NATIVE_INT64; }

std::string cannotRead(const char* name) { return std::format("HDF5: cannot read attribute '{}'", name); }

std::string isNotOne(const char* what, const char* name) {
  return std::format("HDF5: attribute '{}' is not one {}", name, what);
}

}

void AttributesOf::refuse(std::string why) {
  if (!problem_) problem_ = std::move(why);
}

void AttributesOf::missing(const char* name) { refuse(std::format("HDF5: missing attribute '{}'", name)); }

std::optional<AttributesOf::Value> AttributesOf::oneValue(const char* name, H5T_class_t wanted, const char* what) {
  const htri_t exists = H5Aexists(object_, name);
  if (exists == 0) return std::nullopt;
  Value value;
  if (exists > 0) value.attribute = Handle(H5Aopen(object_, name, H5P_DEFAULT), H5Aclose);
  if (value.attribute.ok()) value.type = Handle(H5Aget_type(value.attribute.id()), H5Tclose);
  const Handle space(value.type.ok() ? H5Aget_space(value.attribute.id()) : H5I_INVALID_HID, H5Sclose);
  if (!space.ok()) {
    refuse(cannotRead(name));
    return std::nullopt;
  }
  if (H5Sget_simple_extent_npoints(space.id()) != 1 || H5Tget_class(value.type.id()) != wanted) {
    refuse(isNotOne(what, name));
    return std::nullopt;
  }
  return value;
}

template <typename Number>
std::optional<Number> AttributesOf::number(const char* name) {
  const auto value = oneValue(name, H5T_INTEGER, kNumber);
  if (!value) return std::nullopt;
  Number number{};
  if (H5Aread(value->attribute.id(), nativeType(number), &number) < 0) {
    refuse(cannotRead(name));
    return std::nullopt;
  }
  return number;
}

std::optional<std::string> AttributesOf::text(const char* name) {
  const auto value = oneValue(name, H5T_STRING, kText);
  if (!value) return std::nullopt;
  if (H5Tis_variable_str(value->type.id()) != 0) {
    refuse(isNotOne(kText, name));
    return std::nullopt;
  }
  std::string text(H5Tget_size(value->type.id()), '\0');
  if (H5Aread(value->attribute.id(), value->type.id(), text.data()) < 0) {
    refuse(cannotRead(name));
    return std::nullopt;
  }
  if (const size_t end = text.find('\0'); end != std::string::npos) text.resize(end);
  return text;
}

template <typename Number>
Number AttributesOf::requiredNumber(const char* name) {
  const auto value = number<Number>(name);
  if (!value) missing(name);
  return value.value_or(Number{});
}

std::string AttributesOf::requiredText(const char* name) {
  auto value = text(name);
  if (!value) missing(name);
  return std::move(value).value_or(std::string());
}

template std::optional<uint8_t> AttributesOf::number<uint8_t>(const char*);
template std::optional<uint32_t> AttributesOf::number<uint32_t>(const char*);
template std::optional<uint64_t> AttributesOf::number<uint64_t>(const char*);
template std::optional<int64_t> AttributesOf::number<int64_t>(const char*);
template uint8_t AttributesOf::requiredNumber<uint8_t>(const char*);
template uint32_t AttributesOf::requiredNumber<uint32_t>(const char*);
template uint64_t AttributesOf::requiredNumber<uint64_t>(const char*);
template int64_t AttributesOf::requiredNumber<int64_t>(const char*);

}
