/*
 * SPDX-License-Identifier: MIT
 */

#include "loaded_decoders.h"

#include <algorithm>
#include <format>
#include <numeric>
#include <optional>

#include "decoder_presentation.h"
#include "decoder_save.h"

namespace bitoscope::gui_decode {

bool waitsForPrograms(const DecoderSetup& setup, const DecoderCatalog& catalog) {
  if (catalog.complete) return false;
  const std::vector<std::string> ready = catalog.registry.names();
  return std::ranges::any_of(setup, [&ready](const auto& decoder) { return !std::ranges::contains(ready, decoder.first); });
}

std::vector<std::size_t> everyEntryOf(const DecoderSetup& setup) {
  std::vector<std::size_t> entries(setup.size());
  std::iota(entries.begin(), entries.end(), std::size_t{0});
  return entries;
}

LoadedDecoders loadDecoders(const DecoderSetup& setup, std::span<const std::string> presentation,
                            const decode::DecoderRegistry& registry, std::span<const CapturedChannel> channels) {
  LoadedDecoders loaded;
  std::vector<std::optional<std::size_t>> entries;
  for (std::size_t n = 0; n < setup.size(); ++n) {
    const auto& [name, spec] = setup[n];
    auto config = decoderConfigFromSetup(registry, name, spec, loaded.configs, channels);
    if (config) {
      loaded.configs.push_back(std::move(*config));
      entries.push_back(n);
    } else {
      loaded.skipped.push_back(n);
      loaded.problems.push_back(std::format("decoder '{}' from file was skipped: {}", name, config.error()));
    }
  }
  recordLoadedSetup(loaded.configs, entries, registry);
  applyLoadedPresentations(loaded.configs, entries, presentation, registry);
  return loaded;
}

}
