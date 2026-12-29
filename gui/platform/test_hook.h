/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <imgui.h>

#include <command_channel.h>
#include <dialog_answers.h>
#include <frame_times.h>
#include <frame_times_probe.h>
#include <image_scale.h>
#include <observation.h>
#include <preferences_choice.h>
#include <sequencer.h>

#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "gui_app.h"

#define BITOSCOPE_HOOK_STAMP(hook, phase)                                                                          \
  ((hook) != nullptr ? (hook)->frameTimes().endPhase(bitoscope::gui_test_input::FramePhase::phase,                 \
                                                     bitoscope::gui::steadyNs())                                   \
                     : void())

namespace bitoscope::gui {

struct TestServer {
  std::shared_ptr<void> running;
  std::string note;
};

std::expected<TestServer, std::string> startTestServer(std::string_view token,
                                                       gui_test_input::CommandChannel& channel);

std::optional<std::string> testEnvironment(const char* name);

std::uint64_t steadyNs();

gui_test_input::SessionCapture sessionCaptureOf(const GuiApp::PanelCaptureStatus& panel);

gui_test_input::SessionTrigger sessionTriggerOf(const GuiApp::PanelTrigger& panel);

class TestHook {
 public:
  using Screenshot = std::function<std::expected<gui_test_input::RgbaPicture, std::string>()>;

  struct PresentMode {
    std::function<std::expected<std::string, std::string>(gui_test_input::PresentModeRequest)> apply;
    std::function<std::string()> current;
  };

  static bool requested();

  static gui_test_input::PreferencesChoice choosePreferencesFile(const std::filesystem::path& defaultFile);

  static std::unique_ptr<TestHook> start(GuiApp& app, std::function<void()> wake, PresentMode presentMode);

  ~TestHook();
  TestHook(const TestHook&) = delete;
  TestHook& operator=(const TestHook&) = delete;

  gui_test_input::DialogAnswers& dialogAnswers() { return dialogAnswers_; }

  gui_test_input::FrameTimes& frameTimes() { return frameTimes_; }

  bool busy();

  void injectInput(ImGuiIO& io);

  bool wantsScreenshot() const;

  void answerQuery(const Screenshot& screenshot);

  void finishFrame();

  bool quitRequested() const { return quitRequested_; }

  bool takeCloseRequest() { return std::exchange(closeRequested_, false); }

 private:
  TestHook(GuiApp& app, std::function<void()> wake, PresentMode presentMode);
  void takeArrived();

  GuiApp& app_;
  PresentMode presentMode_;
  gui_test_input::CommandChannel channel_;
  gui_test_input::Sequencer sequencer_;
  gui_test_input::DialogAnswers dialogAnswers_;
  gui_test_input::FrameTimes frameTimes_;
  gui_test_input::FrameTimesProbe probe_;
  gui_test_input::Observation observation_;
  std::shared_ptr<void> server_;
  gui_test_input::FramePlan plan_;
  std::optional<std::string> queryReply_;
  std::uint64_t nowMs_ = 0;
  bool quitRequested_ = false;
  bool closeRequested_ = false;
};

}
