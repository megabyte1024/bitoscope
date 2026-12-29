/*
 * SPDX-License-Identifier: MIT
 */

#include "device_queue.h"

#include "wait_guard.h"

#include <algorithm>
#include <atomic>
#include <expected>
#include <format>
#include <utility>

#include "device_properties.h"
#include "failure_as_error.h"
#include "generator_facet.h"
#include "start_messages.h"

namespace bitoscope::gui_devices {

namespace {

namespace gc = bitoscope::gui_capture;
namespace gp = bitoscope::gui_properties;

std::atomic<uint64_t> openings{0};

class NotOpened final : public host::DeviceLink {
 public:
  explicit NotOpened(std::string_view driverDeviceId) : refusal_(host::notOpenedText(driverDeviceId)) {}

  const host::OpenedDevice& opened() const override { return nothing_; }
  std::optional<std::string> closedReason() const override { return "driver is not open"; }
  std::optional<std::string> deviceLostReason() const override { return std::nullopt; }
  std::expected<std::string, std::string> sendCommand(std::string_view, std::string_view, std::string_view) override {
    return std::unexpected(refusal_);
  }
  std::expected<void, host::PropertiesRefusal> setProperties(std::string_view, std::string_view,
                                                             std::span<const ipc::props::PropertyValue>) override {
    return std::unexpected(host::PropertiesRefusal{refusal_, {}});
  }
  uint64_t postProperties(std::string_view, std::span<const ipc::props::PropertyValue>, Answered answered) override {
    answered(std::unexpected(host::PropertiesRefusal{refusal_, {}}));
    return 0;
  }
  std::optional<host::PropertiesRefusal> giveUp(uint64_t) override { return std::nullopt; }
  void endUnanswering() override {}
  void endWaits() override {}
  void close() override {}

 private:
  const std::string refusal_;
  const host::OpenedDevice nothing_;
};

}

DeviceQueue::DeviceQueue(std::string driver, std::string deviceId, Open open, gui_events::GuiEventQueue& events,
                         gc::AcquireSessionFn acquire, std::chrono::milliseconds answerLimit)
    : driver_(std::move(driver)),
      deviceId_(std::move(deviceId)),
      id_(std::format("{}/{}", driver_, deviceId_)),
      open_(std::move(open)),
      events_(events),
      acquire_(std::move(acquire)),
      answerLimit_(answerLimit),
      former_(std::make_shared<NotOpened>(id_)) {
  thread_ = std::thread([this] { run(); });
}

DeviceQueue::~DeviceQueue() {
  end();
  if (!ended()) wait_guard::mayWait("DeviceQueue::~DeviceQueue");
  thread_.join();
}

void DeviceQueue::open() { post(OpenAfresh{}); }

void DeviceQueue::openForFirmware() { post(OpenIfClosed{}); }

void DeviceQueue::giveBack() { post(GiveBack{}); }

void DeviceQueue::work(uint64_t opening, Work work, Failed failed) {
  post(Task{opening, std::move(work), std::move(failed)});
}

void DeviceQueue::writeFirmware(uint64_t opening, Work work, Failed failed) {
  post(Task{opening, std::move(work), std::move(failed), std::make_shared<gui_events::UnfinishedWrite>()});
}

void DeviceQueue::stopOutputs(uint64_t opening, gp::StopOutputs stops) { post(Stops{opening, std::move(stops)}); }

void DeviceQueue::capture(uint64_t opening, gc::CaptureRunSetup setup, std::shared_ptr<gc::LiveCaptureSlot> slot) {
  post(Capture{opening, std::move(setup), std::move(slot)});
}

void DeviceQueue::post(Entry entry) {
  {
    const std::lock_guard lock(mutex_);
    if (ending_) return;
    entries_.push_back(std::move(entry));
    changed_ = true;
  }
  wake_.notify_one();
}

void DeviceQueue::change(uint64_t opening, std::string facet, PropertyValues values) {
  {
    const std::lock_guard lock(mutex_);
    if (ending_) return;
    for (auto entry = entries_.rbegin(); entry != entries_.rend(); ++entry) {
      Change* const unsent = std::get_if<Change>(&*entry);
      if (unsent == nullptr || unsent->leaving) break;
      if (unsent->opening != opening || unsent->facet != facet) continue;
      std::erase_if(values, [&](const ipc::props::PropertyValue& value) {
        const auto older = std::ranges::find(unsent->values, value.id, &ipc::props::PropertyValue::id);
        if (older == unsent->values.end()) return false;
        *older = value;
        return true;
      });
    }
    if (values.empty()) return;
    entries_.push_back(Change{opening, std::move(facet), std::move(values)});
    changed_ = true;
  }
  wake_.notify_one();
}

void DeviceQueue::leaveOutputsOff(uint64_t opening, std::string facet, PropertyValues off) {
  {
    const std::lock_guard lock(mutex_);
    if (ending_) return;
    const auto behind = std::ranges::find_if(entries_.rbegin(), entries_.rend(), [](const Entry& entry) {
      const Change* const change = std::get_if<Change>(&entry);
      return change == nullptr || change->leaving;
    });
    entries_.erase(std::remove_if(behind.base(), entries_.end(),
                                  [&](const Entry& entry) {
                                    const Change& change = std::get<Change>(entry);
                                    return change.opening == opening && change.facet == facet;
                                  }),
                   entries_.end());
    constexpr bool leaving = true;
    entries_.push_back(Change{opening, std::move(facet), std::move(off), leaving});
    changed_ = true;
  }
  wake_.notify_one();
}

void DeviceQueue::endCapture(uint64_t run, gc::RunEnding ending) {
  {
    const std::lock_guard lock(mutex_);
    if (running_ != nullptr && runningId_ == run) {
      (ending == gc::RunEnding::Stop ? running_->stop : running_->abandon).request_stop();
      endingSeen_ = false;
      changed_ = true;
    } else {
      const auto waiting = std::ranges::find_if(entries_, [run](const Entry& entry) {
        const Capture* const capture = std::get_if<Capture>(&entry);
        return capture != nullptr && capture->setup.run == run;
      });
      if (waiting == entries_.end()) return;
      entries_.erase(waiting);
      const bool stopped = ending == gc::RunEnding::Stop;
      events_.post([run, stopped](const gui_events::GuiEventHandlers& handlers) {
        if (stopped && handlers.onStoppedEmpty) handlers.onStoppedEmpty(run);
        if (handlers.onCaptureFinished) {
          handlers.onCaptureFinished(run, std::unexpected(std::string(
                                              stopped ? acquisition::stoppedBeforeStart()
                                                      : "interrupted before start; nothing was saved")));
        }
      });
      return;
    }
  }
  wake_.notify_one();
}

bool DeviceQueue::writesFirmware() const {
  const std::lock_guard lock(mutex_);
  return writing_ || std::ranges::any_of(entries_, [](const Entry& entry) {
    const Task* const task = std::get_if<Task>(&entry);
    return task != nullptr && task->firmware != nullptr;
  });
}

void DeviceQueue::end() {
  {
    const std::lock_guard lock(mutex_);
    if (ending_) return;
    ending_ = true;
    std::erase_if(entries_, [](Entry& entry) {
      if (Stops* const stops = std::get_if<Stops>(&entry)) {
        stops->stops.then.clear();
        return false;
      }
      const Change* const change = std::get_if<Change>(&entry);
      return change == nullptr || !change->leaving;
    });
    if (running_ != nullptr) running_->abandon.request_stop();
    endingSeen_ = false;
    changed_ = true;
  }
  wake_.notify_one();
}

void DeviceQueue::endNow() {
  std::shared_ptr<host::DeviceLink> link;
  {
    const std::lock_guard lock(mutex_);
    if (writing_) return;
    link = link_;
  }
  endsNow_.request_stop();
  if (link != nullptr) link->endWaits();
}

bool DeviceQueue::ended() const {
  const std::lock_guard lock(mutex_);
  return ended_;
}

bool DeviceQueue::unused() const {
  const std::lock_guard lock(mutex_);
  return !active_ && !sent_ && entries_.empty() && (link_ == nullptr || link_->closedReason().has_value());
}

void DeviceQueue::run() {
  std::unique_lock lock(mutex_);
  for (;;) {
    giveUpOverdue(lock);
    if (!sent_ && !entries_.empty()) {
      std::optional<Entry> entry(std::move(entries_.front()));
      entries_.pop_front();
      active_ = true;
      const Task* const task = std::get_if<Task>(&*entry);
      writing_ = task != nullptr && task->firmware != nullptr;
      lock.unlock();
      std::visit([this](auto& one) { execute(one); }, *entry);
      entry.reset();
      lock.lock();
      active_ = false;
      writing_ = false;
      continue;
    }
    if (ending_ && !sent_) break;
    waitForChange(lock, sent_ ? std::optional(sent_->until) : std::nullopt);
  }
  lock.unlock();
  closeLink();
  former_.reset();
  lock.lock();
  ended_ = true;
  lock.unlock();
  events_.wakeWithNothingToTell();
}

void DeviceQueue::waitForChange(std::unique_lock<std::mutex>& lock, std::optional<Clock::time_point> until) {
  const auto changed = [this] { return changed_; };
  if (until) {
    wake_.wait_until(lock, *until, changed);
  } else {
    wake_.wait(lock, changed);
  }
  changed_ = false;
}

std::expected<host::OpenedDevice, host::OpenRefusal> DeviceQueue::openLink() {
  const uint64_t opening = ++openings;
  auto link = gui_events::failureAsError([&] { return open_(opening, endsNow_.get_token()); });
  if (!link) return std::unexpected(std::move(link.error()));
  host::OpenedDevice opened = (*link)->opened();
  opened.opening = opening;
  const std::lock_guard lock(mutex_);
  link_ = std::move(*link);
  if (endsNow_.stop_requested()) link_->endWaits();
  opening_ = opened.opening;
  return opened;
}

void DeviceQueue::closeLink() {
  if (link_ == nullptr) return;
  link_->close();
  std::shared_ptr<host::DeviceLink> endsUnlocked;
  const std::lock_guard lock(mutex_);
  endsUnlocked = std::exchange(former_, std::exchange(link_, nullptr));
  openedForFirmware_ = false;
}

std::shared_ptr<host::DeviceLink> DeviceQueue::linkFor(uint64_t opening) const {
  return link_ != nullptr && opening == opening_ ? link_ : former_;
}

void DeviceQueue::execute(OpenAfresh&) {
  closeLink();
  const auto opened = openLink();
  events_.post([driver = driver_, deviceId = deviceId_, opened](const gui_events::GuiEventHandlers& handlers) {
    if (handlers.onDeviceOpened) handlers.onDeviceOpened(driver, deviceId, opened);
  });
}

void DeviceQueue::execute(OpenIfClosed&) {
  std::expected<host::OpenedDevice, host::OpenRefusal> opened;
  if (link_ != nullptr && !link_->closedReason()) {
    opened = link_->opened();
    opened->opening = opening_;
  } else {
    closeLink();
    opened = openLink();
    openedForFirmware_ = opened.has_value();
  }
  events_.post([id = id_, opened](const gui_events::GuiEventHandlers& handlers) {
    if (handlers.onFirmwareDeviceOpened) handlers.onFirmwareDeviceOpened(id, opened);
  });
}

void DeviceQueue::execute(GiveBack&) {
  if (openedForFirmware_) closeLink();
}

void DeviceQueue::execute(Change& change) {
  const std::shared_ptr<host::DeviceLink> link = linkFor(change.opening);
  uint64_t ticket = 0;
  {
    const std::lock_guard lock(mutex_);
    ticket = ++tickets_;
    sent_ = Sent{ticket, 0, change.facet, link, Clock::now() + answerLimit_};
  }
  const uint64_t request = link->postProperties(
      change.facet, change.values,
      [this, ticket](host::DeviceLink::PropertiesAnswer answer) { answered(ticket, std::move(answer)); });
  const std::lock_guard lock(mutex_);
  if (sent_ && sent_->ticket == ticket) sent_->request = request;
}

void DeviceQueue::answered(uint64_t ticket, host::DeviceLink::PropertiesAnswer answer) {
  {
    const std::lock_guard lock(mutex_);
    if (!sent_ || sent_->ticket != ticket) return;
    if (!answer) refused(sent_->facet, answer.error().message);
    sent_.reset();
    changed_ = true;
  }
  wake_.notify_one();
}

void DeviceQueue::giveUpOverdue(std::unique_lock<std::mutex>& lock) {
  if (!sent_ || Clock::now() < sent_->until) return;
  const Sent overdue = *sent_;
  const bool endsDriver = running_ == nullptr;
  lock.unlock();
  auto refusal = overdue.link->giveUp(overdue.request);
  if (refusal && endsDriver) overdue.link->endUnanswering();
  if (!refusal || endsDriver) {
    if (auto closed = overdue.link->closedReason()) refusal = host::PropertiesRefusal{std::move(*closed), {}};
  }
  lock.lock();
  if (!sent_ || sent_->ticket != overdue.ticket) return;
  if (!refusal) {
    sent_->until = Clock::now() + answerLimit_;
    return;
  }
  refused(overdue.facet, refusal->message);
  sent_.reset();
}

void DeviceQueue::refused(const std::string& facet, const std::string& reason) {
  events_.post([id = id_, facet, reason](const gui_events::GuiEventHandlers& handlers) {
    if (handlers.onPropertiesRefused) handlers.onPropertiesRefused(id, facet, reason);
  });
}

void DeviceQueue::execute(Stops& stops) {
  const std::shared_ptr<host::DeviceLink> link = linkFor(stops.opening);
  gp::stopOutputsLeftUnknown(stops.stops, *link, id_);
  Change then{stops.opening, {}, {}};
  if (stops.stops.allOff() && !stops.stops.generators.empty()) {
    then.facet = stops.stops.generators.front().facet;
    then.values = std::move(stops.stops.then);
  }
  events_.post([id = id_, answer = std::make_shared<const gp::StopOutputs>(std::move(stops.stops))](
                   const gui_events::GuiEventHandlers& handlers) {
    if (handlers.onOutputsStopped) handlers.onOutputsStopped(id, *answer);
  });
  if (!then.values.empty()) execute(then);
}

void DeviceQueue::execute(Task& task) {
  const auto done = gui_events::failureAsError([&]() -> std::expected<void, std::string> {
    task.work(*linkFor(task.opening));
    return {};
  });
  if (done) return;
  events_.post([failed = std::move(task.failed), why = done.error()](const gui_events::GuiEventHandlers&) { failed(why); });
}

void DeviceQueue::execute(Capture& capture) {
  const std::shared_ptr<host::DeviceLink> link = linkFor(capture.opening);
  gc::CaptureRunSetup& setup = capture.setup;
  setup.device = host::pipe::DriverDevice{id_, link->opened().device};
  setup.transport = link.get();
  setup.driverClosed = [link] { return link->closedReason(); };
  setup.deviceLost = [link] { return link->deviceLostReason(); };
  setup.sleepMs = [this](uint64_t ms) { pauseInCapture(ms); };
  gc::RunControl control;
  {
    const std::lock_guard lock(mutex_);
    running_ = &control;
    runningId_ = setup.run;
    endingSeen_ = true;
    if (ending_) control.abandon.request_stop();
  }
  gc::runCapture(setup, control, events_, *capture.slot, acquire_);
  const std::lock_guard lock(mutex_);
  running_ = nullptr;
  runningId_ = 0;
}

bool DeviceQueue::changeableDuringCapture(const std::string& facet, const std::string& id) const {
  const bool wouldWedgeHardware = gp::isGeneratorFacet(facet);
  if (link_ == nullptr || wouldWedgeHardware) return false;
  for (const ipc::FacetInfo& info : link_->opened().device.facets) {
    if (info.name != facet) continue;
    const ipc::props::Property* const property = device_properties::findProperty(info.properties, id);
    return property != nullptr && property->changeableDuringCapture;
  }
  return false;
}

std::optional<DeviceQueue::Change> DeviceQueue::takeChangeForCapture() {
  for (auto entry = entries_.begin(); entry != entries_.end(); ++entry) {
    if (std::holds_alternative<Stops>(*entry)) continue;
    Change* const waiting = std::get_if<Change>(&*entry);
    if (waiting == nullptr) return std::nullopt;
    if (waiting->opening != opening_) continue;
    Change now{waiting->opening, waiting->facet, {}};
    std::erase_if(waiting->values, [&](const ipc::props::PropertyValue& value) {
      if (!changeableDuringCapture(waiting->facet, value.id)) return false;
      now.values.push_back(value);
      return true;
    });
    if (now.values.empty()) continue;
    if (waiting->values.empty()) entries_.erase(entry);
    return now;
  }
  return std::nullopt;
}

void DeviceQueue::pauseInCapture(uint64_t ms) {
  const Clock::time_point until = Clock::now() + std::chrono::milliseconds(ms);
  std::unique_lock lock(mutex_);
  while (Clock::now() < until) {
    giveUpOverdue(lock);
    if (!std::exchange(endingSeen_, true)) return;
    const bool ending = running_->stop.stop_requested() || running_->abandon.stop_requested();
    if (!sent_ && !ending) {
      if (auto change = takeChangeForCapture()) {
        lock.unlock();
        execute(*change);
        lock.lock();
        continue;
      }
    }
    waitForChange(lock, sent_ ? (std::min)(until, sent_->until) : until);
  }
}

}
