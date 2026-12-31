/*
 * SPDX-License-Identifier: MIT
 */

#include "decode_job_run.h"

#include <algorithm>
#include <exception>
#include <format>
#include <iterator>
#include <new>
#include <stop_token>
#include <utility>

#include "attached_ring.h"
#include "numbers_as_text.h"
#include "ring_creation.h"
#include "ring_layout.h"
#include "work_placement.h"

namespace bitoscope::decoder_host {

using display_text::withThousands;

namespace dec = ipc::decoder;
namespace br = bitoscope::bulk_ring;

namespace {

constexpr auto kWatchInterval = std::chrono::milliseconds(20);
constexpr auto kHeldInterval = std::chrono::milliseconds(2);

template <typename Fact>
void keepFirst(std::optional<Fact>& kept, std::optional<Fact> found) {
  if (found && !kept) kept = std::move(found);
}

}

DecodeJobRun::DecodeJobRun(DecoderPluginClient& client, Request request)
    : client_(client),
      request_(std::move(request)),
      options_(request_.options),
      job_(request_.setup, options_, client.decoder(request_.setup.decoder)) {}

DecodeJobRun::~DecodeJobRun() {
  stopFeed();
  for (RunningItems* const items : opened_) items->close();
  {
    const Lock lock(client_.mutex_);
    client_.jobs_.erase(id_);
  }
  client_.cv_.notify_all();
}

std::expected<JobResult, JobError> DecodeJobRun::run() {
  if (auto ready = prepare(); !ready) return std::unexpected(std::move(ready.error()));
  enlist();
  if (auto ready = openInputs(); !ready) return std::unexpected(std::move(ready.error()));
  Ready started;
  Lock lock(client_.mutex_);
  keepThrown(lock, [&] {
    lock.unlock();
    started = startDecoder();
    if (started) {
      startFeed();
      heard_at_ = nowMs();
    }
    lock.lock();
  });
  if (!started) return std::unexpected(std::move(started.error()));
  superviseUntilOver(lock);
  lock.unlock();
  stopFeed();
  lock.lock();
  handWaiting(lock);
  const JobFacts facts = factsAtEnd(lock);
  lock.unlock();
  if (auto error = verdictOf(facts)) return std::unexpected(std::move(*error));
  return resultOf(facts);
}

std::unexpected<JobError> DecodeJobRun::refusal(JobFailure kind, std::string_view message) const {
  return std::unexpected(JobError{kind, prefixed(request_.setup.decoder, message), 0});
}

DecodeJobRun::Ready DecodeJobRun::prepare() {
  if (const auto closed = client_.closedReason()) {
    return refusal(JobFailure::PluginGone, std::format("decoder plugin is gone: {}", *closed));
  }
  id_ = client_.nextJobId();
  if (auto made = makeRing(); !made) return made;
  if (auto taken = takeInputs(); !taken) return taken;
  job_.lines_over = !ring_;
  job_.inputs_over = inputs_.empty();
  if (job_.shows_bytes && (!options_.on_byte_values || !request_.on_annotations)) {
    return refusal(JobFailure::Refused,
                   "has classes that show bytes, but its annotations go to reader that takes no byte values");
  }
  return {};
}

DecodeJobRun::Ready DecodeJobRun::makeRing() {
  if (!request_.feed) return {};
  try {
    host::DecodeRingSpec spec;
    spec.num_channels = static_cast<uint32_t>(request_.setup.channels.size());
    spec.sample_rate_milli_hz = request_.setup.facts.sampleRateMilliHz;
    spec.slot_count = options_.slot_count;
    spec.slot_payload_bytes = options_.slot_bytes_per_channel * spec.num_channels;
    spec.flush_after_ms = options_.flush_after_ms;
    spec.fill_slots = options_.fill_slots;
    constexpr uint64_t never_stale = UINT64_MAX;
    const br::Timing ring_timing{options_.timing.now_ms, never_stale};
    auto made = host::DecodeRingProducer::create(br::makeRingName(), id_, spec, ring_timing);
    if (!made) return refusal(JobFailure::Refused, made.error());
    ring_.emplace(std::move(*made));
  } catch (const std::bad_alloc&) {
    return refusal(JobFailure::OutOfMemory, "out of memory creating its ring");
  }
  return {};
}

DecodeJobRun::Ready DecodeJobRun::takeInputs() {
  if (request_.inputs == nullptr) return {};
  try {
    for (const dec::InputBinding& b : request_.setup.inputs) {
      inputs_.try_emplace(b.name, b.name, request_.inputs->at(b.name), options_.item_feed_batch);
      job_.inputs.insert(b.name);
    }
  } catch (const std::bad_alloc&) {
    return refusal(JobFailure::OutOfMemory, "out of memory setting up its inputs");
  }
  return {};
}

void DecodeJobRun::enlist() {
  const Lock lock(client_.mutex_);
  client_.jobs_[id_] = &job_;
}

DecodeJobRun::Ready DecodeJobRun::openInputs() {
  const auto news = [&client = client_] {
    {
      const Lock lock(client.mutex_);
      ++client.news_;
    }
    client.cv_.notify_all();
  };
  for (const auto& [name, input] : inputs_) {
    RunningItems* const items = input.running();
    if (items == nullptr) continue;
    if (!items->open(news)) {
      return refusal(JobFailure::Refused, std::format("items of input '{}' go to one job only", name));
    }
    opened_.push_back(items);
  }
  return {};
}

DecodeJobRun::Ready DecodeJobRun::startDecoder() {
  dec::DecodeStart start{request_.setup, {}, {}};
  start.setup.progressStep = options_.progress_step != 0
                                 ? options_.progress_step
                                 : progressStepFor(options_.pacing, request_.setup.facts.totalSamples);
  start.setup.wantsTold = static_cast<bool>(options_.on_told);
  if (ring_) {
    start.ringName = ring_->name();
    start.ring = dec::RingGeometry{ring_->ring().slotCount(), ring_->ring().slotPayloadBytes()};
  }
  if (auto sent = client_.send(dec::DecoderCommand{id_, std::move(start)}, client_.options_.request_timeout); !sent) {
    host::RequestError& e = sent.error();
    if (e.kind == host::RequestFailure::Rejected) {
      return std::unexpected(JobError{JobFailure::Refused, std::move(e.message), 0});
    }
    if (e.kind == host::RequestFailure::Closed) {
      return refusal(JobFailure::PluginGone, std::format("decoder plugin ended before job started: {}", e.message));
    }
    (void)client_.send(dec::DecoderCommand{id_, dec::CancelJob{}}, options_.cancel_grace);
    return refusal(failureOf(e), std::format("decoder plugin did not answer DECODE: {}", e.message));
  }
  if (ring_) ring_->removeNames();
  return {};
}

void DecodeJobRun::startFeed() {
  if (!ring_) return;
  if (options_.on_job_event) options_.on_job_event(JobEvent::FeedStarts);
  feeder_ = std::thread([this] { feedRing(); });
}

void DecodeJobRun::feedRing() {
  if (const cpu::WorkPlacement& placement = client_.options_.placement; !placement.asksNothing()) {
    if (auto placed = cpu::applyToThisThread(placement); !placed) {
      client_.log(std::format("{}: feed thread: {}", client_.name(), placed.error()));
    }
  }
  std::expected<void, FeedError> fed = callFeed();
  {
    const Lock lock(client_.mutex_);
    job_.lines_over = true;
  }
  if (fed) {
    if (auto ended = ring_->end(); !ended) {
      fed = std::unexpected(FeedError{FeedFailure::Failed, ended.error().message});
    }
  } else if (fed.error().kind == FeedFailure::Failed || fed.error().kind == FeedFailure::OutOfMemory) {
    (void)ring_->fail(fed.error().message);
  } else if (fed.error().kind == FeedFailure::Stopped) {
    (void)ring_->fail("host stopped decode job");
  }
  {
    const Lock lock(client_.mutex_);
    if (!fed) job_.notes.feed_error = std::move(fed.error());
    job_.notes.samples_delivered = ring_->nextSample();
    if (options_.on_job_event) options_.on_job_event(JobEvent::FeedDone);
    ++client_.news_;
  }
  client_.cv_.notify_all();
}

std::expected<void, FeedError> DecodeJobRun::callFeed() {
  try {
    return request_.feed(*ring_, stop_);
  } catch (const std::bad_alloc&) {
    return std::unexpected(FeedError{FeedFailure::OutOfMemory, "out of memory feeding job"});
  } catch (const std::exception& e) {
    return std::unexpected(FeedError{FeedFailure::Failed, std::format("feed failed: {}", e.what())});
  }
}

void DecodeJobRun::stopFeed() {
  stop_.store(true);
  if (feeder_.joinable()) feeder_.join();
}

template <typename Step>
void DecodeJobRun::keepThrown(Lock& lock, Step step) {
  try {
    step();
  } catch (...) {
    if (!lock.owns_lock()) lock.lock();
    if (!job_.notes.thrown) job_.notes.thrown = std::current_exception();
    job_.dropWaiting();
  }
}

void DecodeJobRun::superviseUntilOver(Lock& lock) {
  for (;;) {
    handWaiting(lock);
    if (job_.notes.end || client_.closed_) return;
    if (job_.notes.stopped_by_host && graceIsOver()) return endProgram(lock);
    keepThrown(lock, [&] { superviseOnce(lock); });
  }
}

void DecodeJobRun::superviseOnce(Lock& lock) {
  const uint64_t seen = client_.news_;
  if (!job_.notes.stopped_by_host) {
    if (!job_.notes.thrown) {
      takeRequests(lock);
      lookForFailures(lock);
    }
    if (hostMustStop(job_.notes)) return stopDecoder(lock);
    if (answerRequests(lock)) return;
  }
  if (job_.waiting.empty()) waitForNews(lock, seen);
}

void DecodeJobRun::takeRequests(const Lock&) {
  std::ranges::move(job_.wanted, std::back_inserter(asked_));
  job_.wanted.clear();
  if (!asked_.empty()) job_.heard = true;
}

void DecodeJobRun::lookForFailures(const Lock& lock) {
  noteUnread(lock);
  noteSilence(lock);
  job_.notes.cancelled = options_.cancel.stop_requested();
}

void DecodeJobRun::noteSilence(const Lock& lock) {
  const uint64_t silent = silentMs(lock);
  if (silent <= options_.timing.stale_after_ms) return;
  if (ring_closed_) {
    job_.notes.silence =
        std::format("decoder plugin stopped reading and did not say how job ended (silent for {} ms)", silent);
  } else {
    job_.notes.silence = std::format("decoder plugin stopped reading its {} (no heartbeat for {} ms)",
                                     ring_ ? "samples" : "items", silent);
  }
}

void DecodeJobRun::noteUnread(const Lock&) {
  const auto now = Clock::now();
  for (const auto& [name, input] : inputs_) {
    const RunningItems* const items = input.running();
    if (items == nullptr) continue;
    if (!items->full() || std::ranges::contains(asked_, name)) {
      full_since_.erase(name);
      continue;
    }
    if (now - full_since_.try_emplace(name, now).first->second <= kUnreadLimit) continue;
    job_.notes.unread =
        std::format("{} items of input '{}' wait and it does not take them{}: it cannot read running signal",
                    withThousands(items->waiting()), name,
                    asked_.empty() ? std::string() : std::format(", it waits for input '{}'", asked_.front()));
    return;
  }
}

uint64_t DecodeJobRun::silentMs(const Lock&) {
  const uint64_t now = nowMs();
  const bool closes_now =
      ring_ && !ring_closed_ && ring_->ring().consumerState() != br::ConsumerState::Reading;
  ring_closed_ = ring_closed_ || closes_now;
  if (std::exchange(job_.heard, false) || closes_now) heard_at_ = now;
  const bool was_held_back = std::exchange(waits_seen_, client_.reader_waits_over_) != client_.reader_waits_over_;
  if (was_held_back || client_.reader_waits_) held_back_until_ = now;
  const bool reads_ring = ring_ && !ring_closed_;
  if (reads_ring && job_.notes.feed_error) return 0;
  const uint64_t lived_at =
      (std::max)(reads_ring ? ring_->ring().consumerHeartbeatMs() : heard_at_, held_back_until_);
  return now > lived_at ? now - lived_at : 0;
}

uint64_t DecodeJobRun::nowMs() const {
  if (ring_) return ring_->ring().nowMs();
  if (options_.timing.now_ms) return options_.timing.now_ms();
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
}

void DecodeJobRun::stopDecoder(Lock& lock) {
  job_.notes.stopped_by_host = true;
  stop_.store(true);
  cancel_sent_ = Clock::now();
  lock.unlock();
  (void)client_.send(dec::DecoderCommand{id_, dec::CancelJob{}}, options_.cancel_grace);
  lock.lock();
}

bool DecodeJobRun::graceIsOver() const { return Clock::now() - cancel_sent_ > options_.cancel_grace; }

void DecodeJobRun::endProgram(Lock& lock) {
  job_.notes.ended_by_host_after = options_.cancel_grace;
  lock.unlock();
  client_.endProgram();
  lock.lock();
}

void DecodeJobRun::waitForNews(Lock& lock, uint64_t seen) {
  const std::stop_token wakesNoMore;
  const std::stop_token wakes = job_.notes.stopped_by_host ? wakesNoMore : options_.cancel;
  client_.cv_.wait_for(lock, wakes, itemsAreHeld() ? kHeldInterval : kWatchInterval,
                       [this, seen] { return client_.news_ != seen; });
}

bool DecodeJobRun::answerRequests(Lock& lock) {
  if (asked_.empty() || itemsAreHeld()) return false;
  const size_t open = asked_.size();
  std::erase_if(asked_, [&](const std::string& input) { return answer(lock, input); });
  if (asked_.size() == open) return false;
  job_.heard = true;
  return true;
}

bool DecodeJobRun::answer(Lock& lock, const std::string& input) {
  lock.unlock();
  Answered answered = sendItems(input);
  lock.lock();
  keepFirst(job_.notes.undecodable, std::move(answered.undecodable));
  keepFirst(job_.notes.item_failure, std::move(answered.failure));
  keepFirst(job_.notes.out_of_memory, std::move(answered.out_of_memory));
  return !answered.nothing_yet;
}

DecodeJobRun::Answered DecodeJobRun::sendItems(const std::string& input) {
  if (options_.before_item_feed) options_.before_item_feed(input);
  Answered answered;
  if (options_.cancel.stop_requested()) return answered;
  try {
    auto batch = inputs_.at(input).next();
    if (!batch) {
      answered.undecodable = std::move(batch.error());
      return answered;
    }
    if (!*batch) {
      answered.nothing_yet = true;
      return answered;
    }
    if ((*batch)->last) noteInputEnded();
    const auto sent = client_.send(dec::DecoderCommand{id_, std::move(**batch)}, client_.options_.request_timeout);
    if (sent || sent.error().kind == host::RequestFailure::Closed) return answered;
    const host::RequestError& e = sent.error();
    if (e.kind == host::RequestFailure::Rejected || e.kind == host::RequestFailure::Refused) {
      answered.failure = {std::format("decoder plugin refused items of input '{}': {}", input, e.message), false};
    } else {
      answered.failure = {std::format("decoder plugin did not take items of input '{}': {}", input, e.message), true};
    }
  } catch (const std::bad_alloc&) {
    answered.out_of_memory = std::format("out of memory reading items of input '{}'", input);
  }
  return answered;
}

void DecodeJobRun::noteInputEnded() {
  const bool all = std::ranges::all_of(
      inputs_, [](const auto& input) { return input.second.running() != nullptr && input.second.ended(); });
  const Lock lock(client_.mutex_);
  job_.inputs_over = all;
}

bool DecodeJobRun::itemsAreHeld() const {
  return !job_.notes.thrown && options_.hold_items_while && options_.hold_items_while();
}

void DecodeJobRun::handWaiting(Lock& lock) {
  for (size_t left = job_.waiting.size(); left != 0 && !job_.waiting.empty(); --left) {
    std::optional<DecodeJob::Arrived> arrived = std::move(job_.waiting.front());
    job_.waiting.pop_front();
    const uint64_t bytes = arrived->bytes();
    lock.unlock();
    std::optional<std::string> out_of_memory;
    std::exception_ptr threw;
    try {
      out_of_memory = handOn(*arrived);
    } catch (...) {
      threw = std::current_exception();
    }
    arrived.reset();
    lock.lock();
    job_.waiting_bytes -= bytes;
    keepFirst(job_.notes.out_of_memory, std::move(out_of_memory));
    if (threw && !job_.notes.thrown) job_.notes.thrown = threw;
    if (job_.notes.out_of_memory || job_.notes.thrown) job_.dropWaiting();
    if (client_.reader_waits_) client_.cv_.notify_all();
  }
}

std::optional<std::string> DecodeJobRun::handOn(const DecodeJob::Arrived& arrived) {
  if (auto failed = handItems(arrived)) return failed;
  if (auto failed = handAnnotations(arrived)) return failed;
  return handMarks(arrived);
}

std::optional<std::string> DecodeJobRun::handItems(const DecodeJob::Arrived& arrived) {
  const std::vector<dec::StreamItem>& items = arrived.items;
  if (items.empty()) return std::nullopt;
  try {
    if (request_.on_items) {
      request_.on_items(arrived.output, items);
    } else {
      std::vector<dec::StreamItem>& to = result_.items[arrived.output];
      if (options_.before_allocate) {
        options_.before_allocate(AllocationSite::Items, (to.size() + items.size()) * sizeof(dec::StreamItem));
      }
      to.insert(to.end(), items.begin(), items.end());
    }
    items_taken_ += items.size();
  } catch (const std::bad_alloc&) {
    if (request_.on_items) {
      return std::format("out of memory taking its items ({} taken, {} more arriving); rest were discarded",
                         withThousands(items_taken_), withThousands(items.size()));
    }
    std::map<std::string, std::vector<dec::StreamItem>>().swap(result_.items);
    return std::format("out of memory holding its items ({} held, {} more arriving); they were discarded",
                       withThousands(items_taken_), withThousands(items.size()));
  }
  return std::nullopt;
}

std::optional<std::string> DecodeJobRun::handAnnotations(const DecodeJob::Arrived& arrived) {
  const std::vector<dec::Annotation>& batch = arrived.annotations;
  if (batch.empty()) return std::nullopt;
  std::vector<dec::Annotation>& collected = result_.annotations;
  try {
    if (!arrived.byte_values.empty()) options_.on_byte_values(arrived.byte_values);
    if (request_.on_annotations) {
      request_.on_annotations(batch);
    } else {
      if (options_.before_allocate) {
        options_.before_allocate(AllocationSite::Annotations,
                                 (collected.size() + batch.size()) * sizeof(dec::Annotation));
      }
      collected.insert(collected.end(), batch.begin(), batch.end());
    }
    annotations_taken_ += batch.size();
  } catch (const std::bad_alloc&) {
    if (request_.on_annotations) {
      return std::format("out of memory taking its annotations ({} taken, {} more arriving); rest were discarded",
                         withThousands(annotations_taken_), withThousands(batch.size()));
    }
    const size_t held = collected.size();
    std::vector<dec::Annotation>().swap(collected);
    return std::format("out of memory holding its annotations ({} held, {} more arriving); they were discarded",
                       withThousands(held), withThousands(batch.size()));
  }
  return std::nullopt;
}

std::optional<std::string> DecodeJobRun::handMarks(const DecodeJob::Arrived& arrived) {
  try {
    if (arrived.settled != 0 && request_.on_settled) request_.on_settled(arrived.settled);
    if (arrived.told != 0 && options_.on_told) options_.on_told(arrived.told);
  } catch (const std::bad_alloc&) {
    return std::format("out of memory taking its watermark ({} annotations taken)", withThousands(annotations_taken_));
  }
  return std::nullopt;
}

JobFacts DecodeJobRun::factsAtEnd(const Lock&) const {
  JobFacts facts(job_.notes);
  facts.cancelled = options_.cancel.stop_requested();
  facts.closed = client_.closed_;
  facts.counts_samples = ring_ && request_.setup.facts.totalIsBound;
  for (const auto& [name, input] : inputs_) facts.inputs.push_back({name, input.fed(), input.ended()});
  return facts;
}

JobResult DecodeJobRun::resultOf(const JobFacts& facts) {
  JobResult result = std::move(result_);
  result.samples_read = facts.end->samplesRead;
  result.samples_delivered = facts.samples_delivered;
  result.items_read = facts.end->itemsRead;
  for (const JobFacts::Input& input : facts.inputs) result.items_fed += input.items_fed;
  result.told_after_end = std::move(job_.told_after_end);
  return result;
}

}
