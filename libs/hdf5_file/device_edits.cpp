/*
 * SPDX-License-Identifier: MIT
 */

#include "device_edits.h"

#include <cstddef>
#include <cstdint>
#include <new>
#include <span>
#include <string_view>
#include <vector>

#include "crc32c.h"
#include "hdf5_handle.h"

namespace bitoscope::hdf5 {

namespace {

constexpr uint32_t kNotThere = 0;
constexpr uint32_t kUnreadable = 1;

class Content {
 public:
  void addText(std::string_view text) { add({reinterpret_cast<const uint8_t*>(text.data()), text.size()}); }
  void add(std::span<const uint8_t> bytes) {
    addNumber(bytes.size());
    bytes_.insert(bytes_.end(), bytes.begin(), bytes.end());
  }
  void addNumber(uint64_t number) {
    for (int i = 0; i < 8; ++i) bytes_.push_back(static_cast<uint8_t>(number >> (8 * i)));
  }
  uint32_t checksum() const { return host::crc32c(bytes_); }

 private:
  std::vector<uint8_t> bytes_;
};

bool addAttribute(Content& content, hid_t object, const char* name) {
  const Handle attribute(H5Aopen(object, name, H5P_DEFAULT), H5Aclose);
  const Handle type(attribute.ok() ? H5Aget_type(attribute.id()) : H5I_INVALID_HID, H5Tclose);
  if (!type.ok()) return false;
  content.addText(name);
  content.addNumber(static_cast<uint64_t>(H5Tget_class(type.id())));
  const bool is_read_as_addresses = H5Tis_variable_str(type.id()) != 0 || H5Tdetect_class(type.id(), H5T_VLEN) != 0;
  if (is_read_as_addresses) return true;
  std::vector<uint8_t> value(static_cast<size_t>(H5Aget_storage_size(attribute.id())));
  if (!value.empty() && H5Aread(attribute.id(), type.id(), value.data()) < 0) return false;
  content.add(value);
  return true;
}

template <typename Add>
herr_t added(Add add) noexcept {
  try {
    return add() ? 0 : -1;
  } catch (const std::bad_alloc&) {
    return -1;
  }
}

herr_t takeAttribute(hid_t object, const char* name, const H5A_info_t*, void* content) {
  return added([&] { return addAttribute(*static_cast<Content*>(content), object, name); });
}

herr_t takeObject(hid_t group, const char* name, const H5O_info2_t*, void* content) {
  return added([&] {
    const Handle object(H5Oopen(group, name, H5P_DEFAULT), H5Oclose);
    if (!object.ok()) return false;
    static_cast<Content*>(content)->addText(name);
    return H5Aiterate2(object.id(), H5_INDEX_NAME, H5_ITER_INC, nullptr, takeAttribute, content) >= 0;
  });
}

uint32_t checksumOf(hid_t device, const char* name) {
  if (H5Lexists(device, name, H5P_DEFAULT) == 0) return kNotThere;
  const Handle group(H5Gopen2(device, name, H5P_DEFAULT), H5Gclose);
  Content content;
  if (!group.ok() ||
      H5Ovisit3(group.id(), H5_INDEX_NAME, H5_ITER_INC, takeObject, &content, H5O_INFO_BASIC) < 0) {
    return kUnreadable;
  }
  return content.checksum();
}

}

capture::EditsInFile editsOf(hid_t device) {
  return {checksumOf(device, "view"), checksumOf(device, "decoder_setup")};
}

}
