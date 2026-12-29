/*
 * SPDX-License-Identifier: MIT
 */

#include "told_promise.h"

#include <algorithm>
#include <format>
#include <string_view>

namespace bitoscope::decoder_host {

namespace dec = ipc::decoder;

std::string rowName(const dec::DecoderInfo& decoder, uint32_t row) {
  const auto found = std::ranges::find(decoder.rows, row, &dec::Row::id);
  return found == decoder.rows.end() ? std::to_string(row) : found->name;
}

std::expected<uint64_t, std::string> toldLateBy(const dec::DecoderInfo& decoder, std::span<const uint32_t> rows,
                                                const dec::CheckAnswer& answer) {
  for (const uint32_t row : rows) {
    const auto made = std::ranges::find(decoder.rowSources, row, &dec::RowSource::row);
    if (made != decoder.rowSources.end()) {
      const std::string source = rowName(decoder, made->source.row);
      return std::unexpected(std::format("row '{}' of decoder '{}' is made from words of row '{}': trigger on row '{}'",
                                         rowName(decoder, row), decoder.name, source, source));
    }
    const auto told = std::ranges::find(decoder.rows, row, &dec::Row::id);
    if (told != decoder.rows.end() && told->toldLate) {
      return std::unexpected(
          std::format("row '{}' of decoder '{}' comes any time after it has ended, too late for trigger: trigger on other row",
                      told->name, decoder.name));
    }
  }
  if (!answer.lateSamples) {
    return std::unexpected(std::format("decoder '{}' does not tell how far it has read: build it with present kit",
                                       decoder.name));
  }
  return *answer.lateSamples;
}

std::string toldTooLateText(const dec::DecoderInfo& decoder, uint32_t row) {
  return std::format("decoder '{}' tells row '{}' too late for trigger", decoder.name, rowName(decoder, row));
}

std::string toldTooLateText(const dec::DecoderInfo& decoder, std::string_view output) {
  return std::format("decoder '{}' tells output '{}' too late for trigger", decoder.name, output);
}

std::string toldAfterEndText(const dec::DecoderInfo& decoder, uint32_t row) {
  return std::format("decoder '{}' told row '{}' only after signal had ended", decoder.name, rowName(decoder, row));
}

std::string toldAfterEndText(const dec::DecoderInfo& decoder, std::string_view output) {
  return std::format("decoder '{}' told output '{}' only after signal had ended", decoder.name, output);
}

uint64_t lateThrough(uint64_t lower_late, uint64_t upper_late) {
  return lower_late > UINT64_MAX - upper_late ? UINT64_MAX : lower_late + upper_late;
}

}
