/*
 * SPDX-License-Identifier: MIT
 */

#include "test_hook.h"

#include <capture_status.h>
#include <imgui_bridge.h>
#include <path_text.h>
#include <pipe_name.h>
#include <png_write.h>
#include <reply_format.h>

#include <chrono>
#include <format>
#include <fstream>
#include <system_error>
#include <vector>

namespace bitoscope::gui {

namespace gti = gui_test_input;

namespace {

constexpr const char* kTokenVariable = "BITOSCOPE_TEST_INPUT";
constexpr const char* kPreferencesVariable = "BITOSCOPE_PREFERENCES";

std::string saveScreenshot(std::expected<gti::RgbaPicture, std::string> image, const std::string& path,
                           std::uint32_t scale) {
  if (!image) {
    return gti::errorReply(std::format("screenshot: {}", image.error()));
  }
  if (scale > 1) {
    *image = gti::boxDownscale(image->width, image->height, image->rgba, scale);
  }
  const std::vector<std::uint8_t> png = png_write::encodePng(image->width, image->height, image->rgba);
  const std::filesystem::path file = display_text::pathOf(path);
  std::error_code ignored;
  if (file.has_parent_path()) {
    std::filesystem::create_directories(file.parent_path(), ignored);
  }
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  if (!out) {
    return gti::errorReply(std::format("screenshot: cannot open {} for writing", path));
  }
  out.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
  out.close();
  if (!out) {
    return gti::errorReply(std::format("screenshot: writing {} failed", path));
  }
  return gti::screenshotReply(path, static_cast<std::int32_t>(image->width), static_cast<std::int32_t>(image->height));
}

std::vector<gti::SessionCapture> capturesOf(const GuiApp& app) {
  std::vector<gti::SessionCapture> captures;
  for (const GuiApp::PanelCaptureStatus& panel : app.panelCaptureStatuses()) captures.push_back(sessionCaptureOf(panel));
  return captures;
}

std::vector<gti::SessionTrigger> triggersOf(const GuiApp& app) {
  std::vector<gti::SessionTrigger> triggers;
  for (const GuiApp::PanelTrigger& panel : app.panelTriggers()) triggers.push_back(sessionTriggerOf(panel));
  return triggers;
}

}

std::uint64_t steadyNs() {
  return static_cast<std::uint64_t>(
    std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

gti::SessionCapture sessionCaptureOf(const GuiApp::PanelCaptureStatus& panel) {
  return {.name = panel.name,
          .state = std::string(gui_capture::captureStateName(panel.status.state)),
          .stored = panel.status.storedSamples,
          .requested = panel.status.requestedSamples,
          .reason = panel.status.reason};
}

gti::SessionTrigger sessionTriggerOf(const GuiApp::PanelTrigger& panel) {
  gti::SessionTrigger trigger;
  trigger.name = panel.name;
  trigger.text = panel.text;
  trigger.sentence = panel.sentence;
  trigger.unsaved = panel.unsaved;
  trigger.listed = panel.listed;
  trigger.matches = panel.matches;
  trigger.counts = panel.counts;
  trigger.waitsAt = panel.waitsAt;
  trigger.note = panel.note;
  trigger.status = panel.status;
  if (panel.diagram) {
    trigger.diagram = gti::SessionTrigger::Diagram{.rows = panel.diagram->rows,
                                                   .help = panel.diagram->help,
                                                   .tip = panel.diagram->tip,
                                                   .problem = panel.diagram->problem,
                                                   .ghost = panel.diagram->ghost,
                                                   .graph = panel.diagram->graph};
  }
  if (panel.take) {
    trigger.take = gti::SessionTrigger::Take{
      .lines = panel.take->lines, .text = panel.take->text, .ready = panel.take->ready};
  }
  trigger.place = panel.place;
  trigger.problems = panel.problems;
  trigger.items = panel.items;
  return trigger;
}

bool TestHook::requested() {
  const std::optional<std::string> token = testEnvironment(kTokenVariable);
  return token && gti::pipeNameForToken(*token).has_value();
}

gti::PreferencesChoice TestHook::choosePreferencesFile(const std::filesystem::path& defaultFile) {
  const std::optional<std::string> value = testEnvironment(kPreferencesVariable);
  return gti::choosePreferencesFile(requested(), value ? std::optional<std::string_view>(*value) : std::nullopt,
                                    defaultFile);
}

std::unique_ptr<TestHook> TestHook::start(GuiApp& app, std::function<void()> wake, PresentMode presentMode) {
  const std::optional<std::string> token = testEnvironment(kTokenVariable);
  if (!token) {
    return nullptr;
  }
  std::unique_ptr<TestHook> hook(new TestHook(app, std::move(wake), std::move(presentMode)));
  std::expected<TestServer, std::string> server = startTestServer(*token, hook->channel_);
  if (!server) {
    app.logger().log(log::LogLevel::warning, "gui", server.error());
    return nullptr;
  }
  hook->server_ = std::move(server->running);
  app.setFrameProbe(&hook->probe_);
  gti::blockRealInput(ImGui::GetIO());
  app.logger().log(log::LogLevel::info, "gui", server->note);
  return hook;
}

TestHook::TestHook(GuiApp& app, std::function<void()> wake, PresentMode presentMode)
    : app_(app), presentMode_(std::move(presentMode)), probe_(frameTimes_, steadyNs) {
  channel_.setWakeCallback(std::move(wake));
}

TestHook::~TestHook() {
  channel_.close();
  server_.reset();
  app_.setFrameProbe(nullptr);
}

void TestHook::takeArrived() {
  for (gti::CommandChannel::Pending& pending : channel_.take()) {
    sequencer_.push(pending.ticket, std::move(pending.command));
  }
}

bool TestHook::busy() {
  takeArrived();
  return !sequencer_.idle();
}

void TestHook::injectInput(ImGuiIO& io) {
  takeArrived();
  queryReply_.reset();
  nowMs_ = steadyNs() / 1'000'000;
  plan_ = sequencer_.beginFrame(nowMs_, gti::scaleOf(io));
  gti::applyEvents(io, plan_.events);
}

bool TestHook::wantsScreenshot() const {
  return plan_.query && plan_.query->kind == gti::FrameQuery::Kind::Screenshot;
}

void TestHook::answerQuery(const Screenshot& screenshot) {
  ImGuiContext& context = *ImGui::GetCurrentContext();
  observation_.windowNames.clear();
  for (const gti::WindowInfo& window : gti::collectWindows(context)) {
    observation_.windowNames.push_back(window.name);
  }
  observation_.captures = capturesOf(app_);
  frameTimes_.noteCaptures(observation_.captures);
  if (!plan_.query) {
    return;
  }
  switch (plan_.query->kind) {
  case gti::FrameQuery::Kind::Screenshot:
    queryReply_ = saveScreenshot(screenshot(), plan_.query->path, plan_.query->scale);
    break;
  case gti::FrameQuery::Kind::Capture:
    queryReply_ = gti::captureReply(observation_.captures);
    break;
  case gti::FrameQuery::Kind::Trigger:
    queryReply_ = gti::triggerReply(triggersOf(app_));
    break;
  case gti::FrameQuery::Kind::DialogSave:
    dialogAnswers_.queueSave(plan_.query->path);
    queryReply_ = gti::okReply(std::format("queued dialog-save {}", plan_.query->path));
    break;
  case gti::FrameQuery::Kind::DialogOpen:
    dialogAnswers_.queueOpen(plan_.query->path);
    queryReply_ = gti::okReply(std::format("queued dialog-open {}", plan_.query->path));
    break;
  case gti::FrameQuery::Kind::DialogCancel:
    dialogAnswers_.queueCancel();
    queryReply_ = gti::okReply("queued dialog-cancel");
    break;
  case gti::FrameQuery::Kind::Windows:
    queryReply_ = gti::windowsReply(gti::collectWindows(context));
    break;
  case gti::FrameQuery::Kind::Hover:
    queryReply_ = gti::hoverReply(gti::collectHover(context));
    break;
  case gti::FrameQuery::Kind::Info:
    queryReply_ = gti::infoReply(gti::collectInfo(context));
    break;
  case gti::FrameQuery::Kind::FrameMark:
    frameTimes_.mark();
    queryReply_ = gti::frameMarkReply(gti::collectInfo(context).frame + 1);
    break;
  case gti::FrameQuery::Kind::FrameTimes:
    queryReply_ = gti::frameTimesReply(frameTimes_.summarize(plan_.query->selection), presentMode_.current());
    break;
  case gti::FrameQuery::Kind::PresentMode:
    if (const auto mode = presentMode_.apply(plan_.query->presentMode); mode) {
      queryReply_ = gti::presentModeReply(plan_.query->presentMode, *mode);
    } else {
      queryReply_ = gti::errorReply(std::format("present-mode: {}", mode.error()));
    }
    break;
  }
}

void TestHook::finishFrame() {
  for (const gti::Reply& reply : sequencer_.endFrame(nowMs_, std::exchange(queryReply_, std::nullopt), observation_)) {
    channel_.reply(reply.ticket, reply.text);
  }
  if (plan_.quit) {
    quitRequested_ = true;
    plan_.quit = false;
  }
  if (plan_.close) {
    closeRequested_ = true;
    plan_.close = false;
  }
  frameTimes_.endPhase(gti::FramePhase::Hook, steadyNs());
  frameTimes_.commitFrame(static_cast<std::uint64_t>(ImGui::GetFrameCount()), plan_.query.has_value());
}

}
