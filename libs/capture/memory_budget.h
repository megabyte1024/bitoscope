/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <algorithm>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <limits>
#include <optional>
#include <string>

#include "capture_plan.h"
#include "memory_probe.h"
#include "program_words.h"

namespace bitoscope::capture {

struct BudgetSettings {
  std::optional<uint64_t> explicit_budget{};
  std::optional<uint64_t> reserve{};
  std::optional<uint64_t> promised{};
  uint64_t held_back = 0;
  uint64_t trigger_events_in_held_back = 0;
  uint64_t decoder_lines_in_held_back = 0;
  bool fit_explicit_to_ceiling = false;
  std::function<uint64_t(uint64_t arena_bytes)> held_back_for_arena{};
  ProgramWords words{};
};

struct MemoryBudget {
  uint64_t bytes = 0;
  uint64_t available = 0;
  uint64_t reserve = 0;
  uint64_t least_reserve = 0;
  uint64_t held_back = 0;
};

inline uint64_t defaultReserve(uint64_t available) { return available / 5; }

constexpr uint64_t pageTableBytes(uint64_t mapped_bytes) { return mapped_bytes / 512; }

inline uint64_t mayTakeBeside(uint64_t free_now, uint64_t least_reserve, uint64_t beside_blocks) {
  const uint64_t beside_reserve = free_now > least_reserve ? free_now - least_reserve : 0;
  return beside_reserve > beside_blocks ? beside_reserve - beside_blocks : 0;
}

namespace budget_detail {

inline constexpr const char* kHeldBackParts =
    "what capture takes besides its arena: window pool, compression scratch, "
    "capture index and bulk ring's mapping";

inline std::string heldBackParts(uint64_t trigger_events, uint64_t decoder_lines) {
  if (trigger_events == 0) return kHeldBackParts;
  const std::string lines =
      decoder_lines == 0 ? std::string()
                         : std::format(" and {} bytes for samples that wait for decoder of trigger",
                                       plan_detail::withThousands(decoder_lines));
  return std::format("{}, and {} bytes for events trigger may keep{}", kHeldBackParts,
                     plan_detail::withThousands(trigger_events), lines);
}

inline constexpr uint64_t kMax = std::numeric_limits<uint64_t>::max();

inline uint64_t sixtyPercent(uint64_t value) {
  return (value / 100) * 60 + ((value % 100) * 60) / 100;
}

}

namespace budget_detail {

inline uint64_t heldBackFor(const BudgetSettings& settings, uint64_t arena_bytes) {
  const uint64_t linked = settings.held_back_for_arena ? settings.held_back_for_arena(arena_bytes) : 0;
  const uint64_t held_back = linked > kMax - settings.held_back ? kMax : settings.held_back + linked;
  const uint64_t tables = pageTableBytes(arena_bytes);
  return tables > kMax - held_back ? kMax : held_back + tables;
}

inline uint64_t leastReserve(const BudgetSettings& settings, uint64_t reserve) {
  const uint64_t others_may_have = reserve / 4;
  return settings.reserve ? reserve : reserve - others_may_have;
}

inline std::optional<MemoryBudget> promisedBudget(uint64_t available, const BudgetSettings& settings) {
  const uint64_t arena = settings.promised.value_or(0);
  if (arena == 0) return std::nullopt;
  const uint64_t held_back = heldBackFor(settings, arena);
  const uint64_t reserve = settings.reserve.value_or(defaultReserve(available));
  const uint64_t least = leastReserve(settings, reserve);
  if (mayTakeBeside(available, least, held_back) < arena) return std::nullopt;
  return MemoryBudget{arena, available, (std::min)(reserve, available - arena - held_back), least, held_back};
}

inline std::expected<MemoryBudget, std::string> freshBudget(uint64_t available, const MemoryProbe& probe,
                                                            const BudgetSettings& settings) {
  const ProgramWords& words = settings.words;
  if (available == 0) {
    return std::unexpected(std::format("system reports 0 bytes of {}; nothing can be captured until memory is freed",
                                       probe.freeIsCalled()));
  }

  const uint64_t reserve = settings.reserve ? *settings.reserve : defaultReserve(available);
  if (reserve >= available) {
    return std::unexpected(std::format("reserve ({} bytes) leaves nothing of {} bytes of {}; {}",
                                       plan_detail::withThousands(reserve), plan_detail::withThousands(available),
                                       probe.freeIsCalled(), useOneOrFreeMemory({words.smaller_reserve})));
  }
  const uint64_t after_reserve = available - reserve;

  const auto heldFor = [&settings](uint64_t arena_bytes) { return heldBackFor(settings, arena_bytes); };
  const uint64_t held_back = heldFor(0);
  if (held_back >= after_reserve) {
    return std::unexpected(std::format(
        "{} bytes held back outside budget ({}) leave nothing of {} bytes free after reserve of {} out of {} bytes of "
        "{}; {}",
        plan_detail::withThousands(held_back), heldBackParts(settings.trigger_events_in_held_back, settings.decoder_lines_in_held_back),
        plan_detail::withThousands(after_reserve), plan_detail::withThousands(reserve),
        plan_detail::withThousands(available), probe.freeIsCalled(),
        useOneOrFreeMemory({words.fewer_channels, words.shorter_capture, words.fewer_packers, words.smaller_ring})));
  }
  uint64_t ceiling = 0;
  for (uint64_t hi = after_reserve - held_back; ceiling < hi;) {
    const uint64_t mid = ceiling + (hi - ceiling) / 2 + (hi - ceiling) % 2;
    const uint64_t held = heldFor(mid);
    if (held <= after_reserve && mid <= after_reserve - held) {
      ceiling = mid;
    } else {
      hi = mid - 1;
    }
  }

  MemoryBudget budget;
  budget.available = available;
  budget.reserve = reserve;
  budget.least_reserve = leastReserve(settings, reserve);
  if (settings.explicit_budget) {
    const uint64_t asked = *settings.explicit_budget;
    if (asked == 0) return std::unexpected("budget must be more than 0 bytes");
    if (asked > ceiling && settings.fit_explicit_to_ceiling) {
      budget.bytes = ceiling;
      budget.held_back = heldFor(ceiling);
      return budget;
    }
    if (asked > ceiling) {
      const uint64_t held_at_ceiling = heldFor(ceiling);
      const std::string held_back_note =
          held_at_ceiling != 0
              ? std::format(" and {} held back outside budget ({})", plan_detail::withThousands(held_at_ceiling),
                            heldBackParts(settings.trigger_events_in_held_back, settings.decoder_lines_in_held_back))
              : std::string();
      return std::unexpected(std::format(
          "budget of {} bytes is more than this machine can give: at most {} bytes ({} free minus reserve of {}{})",
          plan_detail::withThousands(asked), plan_detail::withThousands(ceiling),
          plan_detail::withThousands(available), plan_detail::withThousands(reserve), held_back_note));
    }
    budget.bytes = asked;
  } else {
    budget.bytes = (std::min)(ceiling, sixtyPercent(available));
    if (budget.bytes == 0) {
      return std::unexpected(std::format(
          "{} bytes of {} leaves budget of 0 bytes after reserve of {}; {}", plan_detail::withThousands(available),
          probe.freeIsCalled(), plan_detail::withThousands(reserve), useOneOrFreeMemory({words.larger_budget})));
    }
  }
  budget.held_back = heldFor(budget.bytes);
  return budget;
}

}

inline std::expected<MemoryBudget, std::string> computeBudget(MemoryProbe& probe,
                                                              const BudgetSettings& settings) {
  const auto available = probe.freePhysicalBytes();
  if (!available) return std::unexpected(available.error());
  if (const auto promised = budget_detail::promisedBudget(*available, settings)) return *promised;
  return budget_detail::freshBudget(*available, probe, settings);
}

}
