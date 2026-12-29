/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <variant>
#include <vector>

namespace bitoscope::trigger_items {

struct DecodedItem {
  uint64_t begin = 0;
  uint64_t end = 0;
  uint32_t row = 0;
  uint32_t kind = 0;
  uint64_t value = 0;
  bool operator==(const DecodedItem&) const = default;
};

enum class Test { Any, Is, Below, Above, Range };

struct Condition {
  Test test = Test::Any;
  bool inverted = false;
  uint32_t digits = 0;
  uint64_t low = 0;
  uint64_t high = 0;
  uint64_t unknown = 0;
  bool operator==(const Condition&) const = default;
};

struct ItemEntry {
  std::vector<uint32_t> kinds{};
  Condition value{};
  uint32_t count = 1;
  bool operator==(const ItemEntry&) const = default;
};

enum class NumberTest { Below, Above, Range };

struct NumberEntry {
  uint32_t items = 1;
  bool highFirst = true;
  bool isSigned = false;
  NumberTest test = NumberTest::Above;
  bool inverted = false;
  int64_t low = 0;
  int64_t high = 0;
  std::vector<uint32_t> kinds{};
  bool operator==(const NumberEntry&) const = default;
};

using ItemsWanted = std::variant<std::vector<ItemEntry>, NumberEntry>;

struct ItemStepRule {
  uint32_t row = 0;
  ItemsWanted wanted{};
  uint64_t number = 0;
  uint64_t every = 0;
  bool operator==(const ItemStepRule&) const = default;
};

inline constexpr uint32_t kMostItems = 256;
inline constexpr uint32_t kMostNumberItems = 4;
inline constexpr uint64_t kMostItemNumber = 1'000'000;
inline constexpr uint64_t kMostEvery = 1024;

}
