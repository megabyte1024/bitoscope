/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace bitoscope::decode {

enum class SettingKind : uint8_t { Id, Channel, Input, Option };

struct SettingField {
  SettingKind kind = SettingKind::Id;
  std::string name;
  bool operator==(const SettingField&) const = default;
};

struct SettingRefusal {
  std::string why;
  std::vector<SettingField> fields{};
  bool operator==(const SettingRefusal&) const = default;
};

}
