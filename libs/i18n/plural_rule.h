/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

namespace bitoscope::i18n {

enum class PlNodeKind : uint8_t {
  Number,
  N,
  Not,
  Mul, Div, Mod,
  Add, Sub,
  Lt, Gt, Le, Ge,
  Eq, Ne,
  And, Or,
  Ternary,
};

struct PlNode {
  PlNodeKind kind = PlNodeKind::Number;
  std::uint64_t value = 0;
  std::size_t a = 0;
  std::size_t b = 0;
  std::size_t c = 0;
};

class PluralRule {
 public:
  static PluralRule germanicDefault();

  static std::expected<PluralRule, std::string> parse(std::string_view header_value);

  std::uint64_t evaluate(std::uint64_t n) const;

  std::uint64_t nplurals() const { return nplurals_; }

 private:
  PluralRule() = default;

  std::uint64_t evalNode(std::size_t index, std::uint64_t n) const;

  std::uint64_t nplurals_ = 2;
  std::vector<PlNode> nodes_;
  std::size_t root_ = 0;
};

}
