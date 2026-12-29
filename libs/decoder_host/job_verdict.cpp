/*
 * SPDX-License-Identifier: MIT
 */

#include "job_verdict.h"

#include <format>
#include <utility>

#include "numbers_as_text.h"
#include "plugin_connection.h"

namespace bitoscope::decoder_host {

using display_text::withThousands;

namespace dec = ipc::decoder;

namespace {

bool feedFailed(const JobNotes& notes, FeedFailure kind) { return notes.feed_error && notes.feed_error->kind == kind; }

bool feedBroke(const JobNotes& notes) {
  return feedFailed(notes, FeedFailure::Failed) || feedFailed(notes, FeedFailure::OutOfMemory);
}

JobError errorOf(const JobFacts& facts, JobFailure kind, std::string message) {
  if (facts.ended_by_host_after) {
    message += std::format("; decoder plugin did not end job within {} ms of CANCEL and was ended",
                           withThousands(static_cast<uint64_t>(facts.ended_by_host_after->count())));
  }
  return JobError{kind, std::move(message), facts.samples_delivered};
}

JobError prefixedError(const JobFacts& facts, JobFailure kind, std::string_view message) {
  return errorOf(facts, kind, prefixed(facts.decoder, message));
}

JobError asDecoderSaid(const JobFacts& facts) {
  return JobError{JobFailure::Failed,
                  facts.end->error.empty() ? prefixed(facts.decoder, "decoder plugin failed job without reason")
                                           : facts.end->error,
                  facts.samples_delivered};
}

std::optional<std::string> whatWasLost(const JobFacts& facts) {
  if (facts.out_of_memory || !facts.end || facts.end->status != dec::DecodeStatus::completed) return std::nullopt;
  const dec::DecodeEnded& end = *facts.end;
  if (facts.counts_samples && end.samplesRead != facts.samples_delivered) {
    return std::format("decoder plugin says it read {} samples, but host delivered {}", withThousands(end.samplesRead),
                       withThousands(facts.samples_delivered));
  }
  if (facts.annotations_received != end.annotationCount) {
    return std::format("decoder plugin says it sent {} annotations, but {} arrived: annotations were lost",
                       withThousands(end.annotationCount), withThousands(facts.annotations_received));
  }
  if (facts.items_received != end.itemCount) {
    return std::format("decoder plugin says it sent {} items, but {} arrived: items were lost",
                       withThousands(end.itemCount), withThousands(facts.items_received));
  }
  uint64_t items_fed = 0;
  for (const JobFacts::Input& input : facts.inputs) {
    if (!input.ended) {
      return std::format("decoder plugin reported job completed before host had fed every item of input '{}' ({} fed)",
                         input.name, withThousands(input.items_fed));
    }
    items_fed += input.items_fed;
  }
  if (!facts.inputs.empty() && end.itemsRead != items_fed) {
    return std::format("decoder plugin says it read {} items, but host fed {}: items were lost",
                       withThousands(end.itemsRead), withThousands(items_fed));
  }
  return std::nullopt;
}

bool decoderFailed(const JobFacts& facts) {
  return facts.end && facts.end->status == dec::DecodeStatus::failure;
}

bool answersBrokenFeed(const JobFacts& facts) { return decoderFailed(facts) && feedBroke(facts); }

bool decoderFailedByItself(const JobFacts& facts) {
  return decoderFailed(facts) && !facts.stopped_by_host && !feedBroke(facts);
}

std::optional<std::string> whatWasLostUnprompted(const JobFacts& facts) {
  return facts.stopped_by_host ? std::nullopt : whatWasLost(facts);
}

JobError verdictOfCancelled(const JobFacts& facts) {
  if (decoderFailedByItself(facts)) return asDecoderSaid(facts);
  if (facts.undecodable) return prefixedError(facts, JobFailure::Failed, *facts.undecodable);
  if (const auto lost = whatWasLostUnprompted(facts)) return prefixedError(facts, JobFailure::Failed, *lost);
  return prefixedError(facts, JobFailure::Cancelled, "cancelled");
}

}

JobFailure failureOf(const host::RequestError& error) {
  switch (error.kind) {
    case host::RequestFailure::Rejected:
      return JobFailure::Refused;
    case host::RequestFailure::TimedOut:
      return JobFailure::NoAnswer;
    case host::RequestFailure::Closed:
      return JobFailure::PluginGone;
    default:
      return JobFailure::Failed;
  }
}

std::string prefixed(std::string_view decoder, std::string_view message) {
  return std::format("decoder '{}': {}", decoder, message);
}

bool hostMustStop(const JobNotes& notes) {
  return notes.thrown || feedBroke(notes) || notes.silence || notes.undecodable || notes.told_late || notes.unread ||
         notes.item_failure || notes.cancelled || notes.out_of_memory;
}

std::optional<JobError> verdictOf(const JobFacts& facts) {
  if (facts.thrown) std::rethrow_exception(facts.thrown);
  if (feedFailed(facts, FeedFailure::Failed)) {
    return prefixedError(facts, JobFailure::Failed, facts.feed_error->message);
  }
  if (facts.cancelled) return verdictOfCancelled(facts);
  if (facts.silence) return prefixedError(facts, JobFailure::Failed, *facts.silence);
  if (decoderFailedByItself(facts)) return asDecoderSaid(facts);
  if (facts.undecodable) return prefixedError(facts, JobFailure::Failed, *facts.undecodable);
  if (facts.told_late) return errorOf(facts, JobFailure::Failed, *facts.told_late);
  if (facts.unread) return prefixedError(facts, JobFailure::Failed, *facts.unread);
  const bool gone_by_itself = !facts.end && facts.closed && !facts.ended_by_host_after;
  if (facts.item_failure && !answersBrokenFeed(facts) && !(facts.item_failure->in_transit && gone_by_itself)) {
    if (decoderFailed(facts)) return asDecoderSaid(facts);
    return prefixedError(facts, JobFailure::Failed, facts.item_failure->message);
  }
  if (const auto lost = whatWasLostUnprompted(facts)) return prefixedError(facts, JobFailure::Failed, *lost);
  if (facts.out_of_memory) return prefixedError(facts, JobFailure::OutOfMemory, *facts.out_of_memory);
  if (feedFailed(facts, FeedFailure::OutOfMemory)) {
    return prefixedError(facts, JobFailure::OutOfMemory, facts.feed_error->message);
  }
  if (!facts.end) {
    return prefixedError(facts, JobFailure::PluginGone,
                         std::format("decoder plugin ended during job: {}", facts.closed.value_or("closed")));
  }
  switch (facts.end->status) {
    case dec::DecodeStatus::completed:
      if (facts.feed_error) {
        return prefixedError(facts, JobFailure::Failed,
                             std::format("decoder plugin reported job completed before host had delivered every "
                                         "sample ({} delivered)", withThousands(facts.samples_delivered)));
      }
      if (const auto lost = whatWasLost(facts)) return prefixedError(facts, JobFailure::Failed, *lost);
      return std::nullopt;
    case dec::DecodeStatus::failure:
      return asDecoderSaid(facts);
    case dec::DecodeStatus::cancelled:
      return prefixedError(facts, JobFailure::Failed, "decoder plugin cancelled job, which host did not ask for");
    case dec::DecodeStatus::unspecified:
    default:
      return prefixedError(facts, JobFailure::Failed,
                           std::format("decoder plugin ended job with status this host does not know ({})",
                                       static_cast<unsigned>(facts.end->status)));
  }
}

}
