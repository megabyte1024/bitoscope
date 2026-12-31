/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <map>
#include <string>
#include <string_view>

namespace bitoscope::decode {

class Decoder;

class SettingNames {
 public:
  SettingNames() = default;
  explicit SettingNames(const Decoder& decoder);

  std::string name(std::string_view setting) const;
  std::string value(std::string_view option, std::string_view value) const;
  bool operator==(const SettingNames&) const = default;

 private:
  using Names = std::map<std::string, std::string>;

  Names names_;
  std::map<std::string, Names> values_;
};

}
