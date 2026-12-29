/*
 * SPDX-License-Identifier: MIT
 */

#include "asked_decoders.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <iterator>
#include <utility>

#include "capture_planning.h"
#include "start_messages.h"

namespace bitoscope::acquisition {

using trigger_items::SourceNeeds;
using trigger_items::StartableSource;

namespace {

constexpr std::chrono::milliseconds kLookForUserEvery{10};

using Wait = std::expected<bool, std::string> (StartableSource::*)(std::chrono::milliseconds);

std::expected<void, std::string> waitUnlessUserEnds(StartableSource& source, Wait wait, const AcquisitionSeams& seams) {
  for (;;) {
    const auto reached = (source.*wait)(kLookForUserEvery);
    if (!reached) return std::unexpected(std::format("cannot arm trigger - nothing was started: {}", reached.error()));
    if (*reached) return {};
    if (auto ended = endedBeforeStart(seams.abandon, seams.stop)) return std::unexpected(std::move(ended->text));
  }
}

}

AskedDecoders& AskedDecoders::operator=(AskedDecoders&& other) noexcept {
  letGo();
  sources_ = std::move(other.sources_);
  return *this;
}

std::expected<AskedDecoders, std::string> AskedDecoders::ask(const AcquireRequest& request,
                                                             const AcquisitionSeams& seams) {
  const auto wanted = decodersOf(request, seams.samples_per_window);
  if (!wanted) return std::unexpected(wanted.error());
  AskedDecoders asked;
  if (wanted->decoders.empty()) return asked;
  if (seams.trigger_decoders == nullptr) return std::unexpected(noDecodersForTrigger());
  auto sources = seams.trigger_decoders->ask(*wanted);
  if (!sources) return std::unexpected(std::format("cannot arm trigger: {}", sources.error()));
  std::ranges::move(*sources, std::back_inserter(asked.sources_));
  return asked;
}

std::expected<SourceNeeds, std::string> AskedDecoders::waitChecked(const AcquisitionSeams& seams) {
  SourceNeeds all;
  for (const auto& source : sources_) {
    if (auto checked = waitUnlessUserEnds(*source, &StartableSource::waitChecked, seams); !checked) {
      return std::unexpected(std::move(checked.error()));
    }
    addNeeds(all, source->needs());
  }
  return all;
}

std::expected<void, std::string> AskedDecoders::start(const AcquisitionSeams& seams) {
  for (const auto& source : sources_) source->start();
  for (const auto& source : sources_) {
    if (auto started = waitUnlessUserEnds(*source, &StartableSource::waitStarted, seams); !started) return started;
  }
  return {};
}

void AskedDecoders::letGo() {
  for (const auto& source : sources_) source->letGo();
  sources_.clear();
}

}
