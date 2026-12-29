/*
 * SPDX-License-Identifier: MIT
 */

#include "firmware_update_model.h"

#include "failure_as_error.h"
#include "file_worker.h"
#include "firmware_file.h"
#include "path_text.h"
#include "wait_guard.h"

#include <deque>
#include <expected>
#include <filesystem>
#include <format>
#include <utility>
#include <variant>
#include <vector>

namespace bitoscope::gui_firmware {

namespace fw = bitoscope::ipc::firmware;
using gui_events::failureAsError;

namespace {

bool isBusy(Stage stage) { return stage == Stage::Reading || stage == Stage::Working || stage == Stage::Running; }

}

void FirmwareEventBoard::onFacetEvent(std::string_view driverDeviceId, const ipc::FacetEvent& event) {
  if (event.facet != fw::kFacetName) return;
  const auto decoded = fw::decodeEvent(event.payload);
  if (!decoded) return;
  {
    std::lock_guard lock(mutex_);
    Latest& latest = latest_[std::string(driverDeviceId)];
    if (const auto* progress = std::get_if<fw::Progress>(&*decoded)) {
      latest.progress = *progress;
    } else {
      latest.finished = std::get<fw::Finished>(*decoded);
    }
  }
  wake();
}

void FirmwareEventBoard::wake() {
  {
    std::lock_guard lock(mutex_);
    ++count_;
  }
  news_.notify_all();
}

void FirmwareEventBoard::waitForNews(uint64_t& seen, std::chrono::steady_clock::time_point until) {
  wait_guard::mayWait("FirmwareEventBoard::waitForNews");
  std::unique_lock lock(mutex_);
  news_.wait_until(lock, until, [&] { return seen != count_; });
  seen = count_;
}

FirmwareEventBoard::Latest FirmwareEventBoard::latest(std::string_view driverDeviceId) const {
  std::lock_guard lock(mutex_);
  const auto found = latest_.find(driverDeviceId);
  return found == latest_.end() ? Latest{} : found->second;
}

void FirmwareEventBoard::clear(std::string_view driverDeviceId) {
  std::lock_guard lock(mutex_);
  if (const auto found = latest_.find(driverDeviceId); found != latest_.end()) latest_.erase(found);
}

class FirmwareUpdateModel::Update : public std::enable_shared_from_this<Update> {
 public:
  Update(Device device, gui_file_work::FileWorker& files, std::string driverDeviceId, fw::FirmwareUpdateInfo info,
         FirmwareEventBoard& board, std::chrono::milliseconds statusEvery);

  const fw::FirmwareUpdateInfo& info() const { return info_; }
  ModelView view() const;
  void chooseFile(std::string path);
  template <typename Change>
  void changeAndCheck(Change change);
  void start();
  void startProgram();
  void cancel(bool confirmCannotCapture);
  void letGo();

 private:
  using Client = host::pipe::FirmwareUpdateClient;
  using Job = std::function<void(Client& client)>;
  using Clock = std::chrono::steady_clock;
  using FileBytes = std::expected<std::vector<uint8_t>, std::string>;

  Client clientOf(host::DeviceLink& link) const;
  void fileRead(const std::string& path, FileBytes file);
  void post(Job job);
  void serve(Client& client);
  void begin(std::string message);
  void write(std::function<std::expected<void, std::string>(Client& client)> request);
  void follow(Client& client, const host::DeviceLink& link, std::optional<std::string> refusal);
  void checkNow(Client& client);
  void jobFailed(const std::string& why);
  void finishRefused(std::string message, std::optional<fw::Verdict> verdict);
  void finishInterrupted(std::string_view why);
  std::string modelArgument() const;

  const Device device_;
  gui_file_work::FileWorker& files_;
  const std::string driverDeviceId_;
  const fw::FirmwareUpdateInfo info_;
  FirmwareEventBoard& board_;
  const std::chrono::milliseconds statusEvery_;

  mutable std::mutex mutex_;
  std::deque<Job> jobs_;
  ModelView view_;
  std::optional<uint32_t> uploadId_;
  std::optional<fw::Finished> statusFinished_;
  bool installs_ = false;
};

FirmwareUpdateModel::Update::Update(Device device, gui_file_work::FileWorker& files, std::string driverDeviceId,
                                    fw::FirmwareUpdateInfo info, FirmwareEventBoard& board,
                                    std::chrono::milliseconds statusEvery)
    : device_(std::move(device)),
      files_(files),
      driverDeviceId_(std::move(driverDeviceId)),
      info_(std::move(info)),
      board_(board),
      statusEvery_(statusEvery) {
  view_.inBootloader = info_.running == fw::Running::bootloader;
  view_.deviceModel = info_.model;
}

FirmwareUpdateModel::Update::Client FirmwareUpdateModel::Update::clientOf(host::DeviceLink& link) const {
  return Client(host::FacetClient(link, driverDeviceId_, std::string(host::pipe::kFirmwareUpdateFacetName)), info_);
}

void FirmwareUpdateModel::Update::post(Job job) {
  {
    std::lock_guard lock(mutex_);
    jobs_.push_back(std::move(job));
  }
  board_.wake();
  device_.ask(
      [self = shared_from_this()](host::DeviceLink& link) {
        Client client = self->clientOf(link);
        self->serve(client);
      },
      [self = shared_from_this()](const std::string& why) {
        self->letGo();
        self->jobFailed(why);
      });
}

void FirmwareUpdateModel::Update::serve(Client& client) {
  for (;;) {
    Job job;
    {
      std::lock_guard lock(mutex_);
      if (jobs_.empty()) return;
      job = std::move(jobs_.front());
      jobs_.pop_front();
    }
    const auto done = failureAsError([&]() -> std::expected<void, std::string> {
      job(client);
      return {};
    });
    if (!done) jobFailed(done.error());
    if (device_.changed) device_.changed();
  }
}

void FirmwareUpdateModel::Update::letGo() {
  std::lock_guard lock(mutex_);
  jobs_.clear();
}

ModelView FirmwareUpdateModel::Update::view() const {
  std::lock_guard lock(mutex_);
  ModelView copy = view_;
  if (copy.stage == Stage::Running) {
    const FirmwareEventBoard::Latest latest = board_.latest(driverDeviceId_);
    if (latest.progress) copy.progress = latest.progress;
    const std::optional<fw::Finished> done = latest.finished ? latest.finished : statusFinished_;
    if (done) {
      copy.finished = done;
      copy.stage = Stage::Finished;
    }
  }
  return copy;
}

std::string FirmwareUpdateModel::Update::modelArgument() const {
  return view_.inBootloader ? view_.chosenModel : std::string();
}

void FirmwareUpdateModel::Update::finishRefused(std::string message, std::optional<fw::Verdict> verdict) {
  std::lock_guard lock(mutex_);
  view_.stage = Stage::Refused;
  view_.message = std::move(message);
  view_.verdict = verdict;
}

void FirmwareUpdateModel::Update::jobFailed(const std::string& why) {
  if (view().stage == Stage::Working) {
    finishRefused(std::format("File could not be checked: {}", why), std::nullopt);
    return;
  }
  std::lock_guard lock(mutex_);
  view_.message = why;
}

void FirmwareUpdateModel::Update::finishInterrupted(std::string_view why) {
  std::lock_guard lock(mutex_);
  statusFinished_ = fw::Finished{fw::Outcome::failed, std::format("Update was interrupted: {}", why), !installs_};
}

void FirmwareUpdateModel::Update::chooseFile(std::string path) {
  {
    std::lock_guard lock(mutex_);
    if (isBusy(view_.stage)) return;
    view_.stage = Stage::Reading;
    view_.file = path;
    view_.message = "Checking file...";
    view_.verdict.reset();
    view_.fileModel.clear();
    view_.progress.reset();
    view_.finished.reset();
    view_.cancelNeedsConfirmation = false;
    view_.cancelRequested = false;
    uploadId_.reset();
  }
  const auto answer = [update = weak_from_this(), path](FileBytes file) {
    if (const auto self = update.lock()) self->fileRead(path, std::move(file));
  };
  files_.read(
      [answer, path]() -> gui_file_work::FileWorker::Then {
        return [answer, file = firmware_file::readFirmwareFile(display_text::pathOf(path))]() mutable {
          answer(std::move(file));
        };
      },
      [answer](const std::string& why) { answer(std::unexpected(std::format("cannot be read: {}", why))); });
}

void FirmwareUpdateModel::Update::fileRead(const std::string& path, FileBytes file) {
  if (!file) {
    finishRefused(std::format("File '{}' {}", path, file.error()), std::nullopt);
    return;
  }
  {
    std::lock_guard lock(mutex_);
    view_.stage = Stage::Working;
  }
  post([this, path, bytes = std::move(*file)](Client& client) {
    const auto id = client.upload(bytes, display_text::pathText(display_text::pathOf(path).filename()));
    if (!id) {
      finishRefused(id.error(), std::nullopt);
      return;
    }
    {
      std::lock_guard lock(mutex_);
      uploadId_ = *id;
    }
    checkNow(client);
  });
}

void FirmwareUpdateModel::Update::checkNow(Client& client) {
  uint32_t id = 0;
  std::string model;
  host::pipe::FirmwareConfirmations confirmed;
  {
    std::lock_guard lock(mutex_);
    if (!uploadId_) return;
    id = *uploadId_;
    model = modelArgument();
    confirmed = {view_.confirmUnknownFile, view_.confirmOtherModel};
  }
  const auto reply = client.check(id, model, confirmed);
  std::lock_guard lock(mutex_);
  if (!reply) {
    view_.stage = Stage::Refused;
    view_.message = reply.error();
    view_.verdict.reset();
    return;
  }
  view_.verdict = reply->verdict;
  view_.fileModel = reply->fileModel;
  view_.message = reply->message;
  view_.stage = reply->verdict == fw::Verdict::fits ? Stage::Ready : Stage::Refused;
}

template <typename Change>
void FirmwareUpdateModel::Update::changeAndCheck(Change change) {
  {
    std::lock_guard lock(mutex_);
    change(view_);
    if (!uploadId_ || (view_.stage != Stage::Ready && view_.stage != Stage::Refused)) return;
    view_.stage = Stage::Working;
    view_.message = "Checking file...";
  }
  post([this](Client& client) { checkNow(client); });
}

void FirmwareUpdateModel::Update::begin(std::string message) {
  view_.stage = Stage::Running;
  view_.message = std::move(message);
  view_.progress.reset();
  view_.finished.reset();
  view_.cancelNeedsConfirmation = false;
  view_.cancelRequested = false;
  statusFinished_.reset();
}

void FirmwareUpdateModel::Update::write(std::function<std::expected<void, std::string>(Client& client)> request) {
  board_.clear(driverDeviceId_);
  device_.writeFirmware(
      [self = shared_from_this(), request = std::move(request)](host::DeviceLink& link) {
        Client client = self->clientOf(link);
        const auto started = failureAsError([&] { return request(client); });
        self->follow(client, link, started ? std::nullopt : std::optional(started.error()));
        if (self->device_.changed) self->device_.changed();
      },
      [self = shared_from_this()](const std::string& why) { self->finishInterrupted(why); });
}

void FirmwareUpdateModel::Update::follow(Client& client, const host::DeviceLink& link,
                                         std::optional<std::string> refusal) {
  Clock::time_point nextStatus = refusal ? Clock::now() : Clock::now() + statusEvery_;
  FirmwareEventBoard::Latest seen;
  uint64_t news = 0;
  std::string interrupted;
  for (;;) {
    serve(client);
    const FirmwareEventBoard::Latest latest = board_.latest(driverDeviceId_);
    if (latest != seen) {
      seen = latest;
      if (device_.changed) device_.changed();
    }
    if (latest.finished) return;
    if (const auto closed = link.closedReason()) {
      interrupted = *closed;
      break;
    }
    if (Clock::now() < nextStatus) {
      board_.waitForNews(news, nextStatus);
      continue;
    }
    const auto status = failureAsError([&] { return client.status(); });
    nextStatus = Clock::now() + statusEvery_;
    if (!status) continue;
    if (status->running) {
      refusal.reset();
      continue;
    }
    if (!refusal && status->last && std::holds_alternative<fw::Finished>(*status->last)) {
      std::lock_guard lock(mutex_);
      statusFinished_ = std::get<fw::Finished>(*status->last);
      return;
    }
    interrupted = "driver writes nothing and gives no result";
    break;
  }
  if (refusal) {
    finishRefused(std::move(*refusal), std::nullopt);
    return;
  }
  finishInterrupted(interrupted);
}

void FirmwareUpdateModel::Update::start() {
  uint32_t id = 0;
  std::string model;
  host::pipe::FirmwareConfirmations confirmed;
  {
    std::lock_guard lock(mutex_);
    if (view_.stage != Stage::Ready || !uploadId_) return;
    id = *uploadId_;
    model = modelArgument();
    confirmed = {view_.confirmUnknownFile, view_.confirmOtherModel};
    begin("Starting update...");
    installs_ = true;
  }
  write([id, model = std::move(model), confirmed](Client& client) { return client.start(id, model, confirmed); });
}

void FirmwareUpdateModel::Update::startProgram() {
  {
    std::lock_guard lock(mutex_);
    if (isBusy(view_.stage)) return;
    begin("Restarting analyzer...");
    installs_ = false;
  }
  write([](Client& client) { return client.startProgram(); });
}

void FirmwareUpdateModel::Update::cancel(bool confirmCannotCapture) {
  {
    std::lock_guard lock(mutex_);
    if (view_.stage != Stage::Running) return;
  }
  post([this, confirmCannotCapture](Client& client) {
    const auto answer = client.cancel(confirmCannotCapture);
    std::lock_guard lock(mutex_);
    if (!answer) {
      view_.message = answer.error();
    } else if (*answer == fw::CancelAnswer::accepted) {
      view_.cancelRequested = true;
      view_.cancelNeedsConfirmation = false;
      view_.message = "Stopping update...";
    } else if (*answer == fw::CancelAnswer::needsConfirmation) {
      view_.cancelNeedsConfirmation = true;
    } else {
      view_.message = "Update is almost done and can no longer be stopped.";
    }
  });
}

FirmwareUpdateModel::FirmwareUpdateModel(Device device, gui_file_work::FileWorker& files, std::string driverDeviceId,
                                         fw::FirmwareUpdateInfo info, FirmwareEventBoard& board,
                                         std::chrono::milliseconds statusEvery)
    : update_(std::make_shared<Update>(std::move(device), files, std::move(driverDeviceId), std::move(info), board,
                                       statusEvery)) {}

FirmwareUpdateModel::~FirmwareUpdateModel() { update_->letGo(); }

const fw::FirmwareUpdateInfo& FirmwareUpdateModel::info() const { return update_->info(); }

ModelView FirmwareUpdateModel::view() const { return update_->view(); }

bool FirmwareUpdateModel::busy() const { return isBusy(view().stage); }

void FirmwareUpdateModel::chooseFile(std::string path) { update_->chooseFile(std::move(path)); }

void FirmwareUpdateModel::setChosenModel(std::string model) {
  update_->changeAndCheck([&](ModelView& view) { view.chosenModel = std::move(model); });
}

void FirmwareUpdateModel::setConfirmUnknownFile(bool confirmed) {
  update_->changeAndCheck([&](ModelView& view) { view.confirmUnknownFile = confirmed; });
}

void FirmwareUpdateModel::setConfirmOtherModel(bool confirmed) {
  update_->changeAndCheck([&](ModelView& view) { view.confirmOtherModel = confirmed; });
}

void FirmwareUpdateModel::start() { update_->start(); }

void FirmwareUpdateModel::startProgram() { update_->startProgram(); }

void FirmwareUpdateModel::cancel(bool confirm_cannot_capture) { update_->cancel(confirm_cannot_capture); }

}
