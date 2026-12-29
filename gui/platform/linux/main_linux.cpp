/*
 * SPDX-License-Identifier: MIT
 */

#include "vulkan_device.h"

#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_WAYLAND
#include <GLFW/glfw3native.h>

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>

#include <preferences_file.h>
#include <window_placement.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <cursor_theme.h>
#include <frame_loop.h>
#include <wake_gate.h>
#include <wayland_output.h>
#include <wayland_restore_size.h>
#include <paste_into_field.h>
#include <window_system.h>
#include <xdg_config.h>

#include "clipboard_thread.h"
#include "color_scheme_watcher.h"
#include "gui_app.h"
#include "hang_up_watch.h"
#include "linux_platform.h"
#include "persistent_mappings.h"
#include "renderer_backend.h"
#include "tr.h"
#include "unfinished_write.h"
#include "vulkan_waveform_renderer.h"
#include "wayland_clipboard.h"
#include "wayland_connection.h"
#include "wayland_frames.h"
#include "window_icon.h"
#include "x11_clipboard.h"

#ifdef BITOSCOPE_GUI_TEST_HOOK
#include "test_hook.h"
#else
#define BITOSCOPE_HOOK_STAMP(hook, phase) ((void)0)
#endif

namespace {

using bitoscope::gui::GuiApp;
using bitoscope::gui::tr;
using bitoscope::gui::linux_platform::ColorSchemeWatcher;
using bitoscope::gui::linux_platform::DialogStage;
using bitoscope::gui::linux_platform::HangUpWatch;
using bitoscope::gui::linux_platform::LinuxPlatformServices;
using bitoscope::gui::linux_platform::onWayland;
using bitoscope::gui::linux_platform::TrackedPlacement;
using bitoscope::gui::linux_platform::VulkanDevice;
using bitoscope::gui::linux_platform::VulkanWaveformRenderer;
using bitoscope::gui::linux_platform::WaylandConnection;

constexpr char kWindowTitle[] = "bitoscope";
constexpr int kInitialWidth = 1280;
constexpr int kInitialHeight = 800;
constexpr std::chrono::milliseconds kDialogNoteDelay{500};
constexpr std::chrono::milliseconds kLongestWaitAtEnd{2000};

class GraphicsRecovery;

struct WindowState {
  TrackedPlacement placement;
  bitoscope::gui_linux::WaylandRestoreSize restoreSize;
  float newDpiScale = 0;
  std::atomic<bool> systemThemeChanged{false};
  std::string graphicsProblem;
  bool pictureIsDue = false;
  std::uint64_t events = 0;
  bitoscope::gui_clipboard::PasteIntoField* paste = nullptr;
  GraphicsRecovery* graphics = nullptr;
  const WaylandConnection* display = nullptr;
#ifdef BITOSCOPE_GUI_TEST_HOOK
  bitoscope::gui::TestHook* testHook = nullptr;
  bool hookQuit = false;
#endif
};

bool displayIsGone(const WindowState& state) { return state.display != nullptr && state.display->isGone(); }

void takeEvents(const WindowState& state) {
  const bool pollingWouldNeverReturn = displayIsGone(state);
  if (!pollingWouldNeverReturn) glfwPollEvents();
}

void waitForEvents(const WindowState& state, std::chrono::duration<double> limit) {
  if (!displayIsGone(state)) glfwWaitEventsTimeout(limit.count());
}

std::atomic<bool> gEndAskedBySystem{false};
static_assert(std::atomic<bool>::is_always_lock_free);

class EndsOnTerminationSignals {
 public:
  EndsOnTerminationSignals() {
    struct sigaction ends {};
    ends.sa_handler = [](int) { gEndAskedBySystem = true; };
    for (std::size_t i = 0; i < kSignals.size(); ++i) {
      sigaction(kSignals[i], nullptr, &before_[i]);
      const bool startedWithNohup = before_[i].sa_handler == SIG_IGN;
      if (!startedWithNohup) {
        sigaction(kSignals[i], &ends, nullptr);
      }
    }
  }
  ~EndsOnTerminationSignals() {
    for (std::size_t i = 0; i < kSignals.size(); ++i) {
      sigaction(kSignals[i], &before_[i], nullptr);
    }
  }
  EndsOnTerminationSignals(const EndsOnTerminationSignals&) = delete;
  EndsOnTerminationSignals& operator=(const EndsOnTerminationSignals&) = delete;

 private:
  static constexpr std::array kSignals{SIGTERM, SIGINT, SIGHUP};
  std::array<struct sigaction, kSignals.size()> before_{};
};

std::vector<std::string> gGlfwErrors;

void onGlfwError(int code, const char* description) {
  std::string line = std::format("GLFW error 0x{:05X}: {}", code, description != nullptr ? description : "");
  std::fprintf(stderr, "bitoscope: %s\n", line.c_str());
  gGlfwErrors.push_back(std::move(line));
}

void applyWaylandCursorThemeWorkaround(const bitoscope::gui_prefs::Preferences& lastTime) {
  const bool themeSet = std::getenv("XCURSOR_THEME") != nullptr;
  const bool sizeSet = std::getenv("XCURSOR_SIZE") != nullptr;
  if (themeSet && sizeSet) {
    return;
  }

  const char* xdgCurrentDesktopEnv = std::getenv("XDG_CURRENT_DESKTOP");
  const std::optional<std::string_view> xdgCurrentDesktop =
    xdgCurrentDesktopEnv != nullptr ? std::optional<std::string_view>(xdgCurrentDesktopEnv) : std::nullopt;

  std::optional<std::string> kcminputrcText;
  const char* xdgConfigHome = std::getenv("XDG_CONFIG_HOME");
  const char* home = std::getenv("HOME");
  const std::string configHome = bitoscope::gui_linux::configHome(
    xdgConfigHome != nullptr ? std::optional<std::string_view>(xdgConfigHome) : std::nullopt,
    home != nullptr ? std::optional<std::string_view>(home) : std::nullopt);
  if (!configHome.empty()) {
    if (std::ifstream file(std::filesystem::path(configHome) / "kcminputrc", std::ios::binary);
        file) {
      std::ostringstream contents;
      contents << file.rdbuf();
      kcminputrcText = contents.str();
    }
  }
  const std::optional<std::string_view> kcminputrcView =
    kcminputrcText ? std::optional<std::string_view>(*kcminputrcText) : std::nullopt;

  const bitoscope::gui_linux::DesktopCursor cursor = bitoscope::gui_linux::desktopCursor(
    xdgCurrentDesktop, kcminputrcView,
    lastTime.systemCursorTheme.empty() ? std::nullopt : std::optional<std::string_view>(lastTime.systemCursorTheme),
    lastTime.systemCursorSize == 0 ? std::nullopt : std::optional<std::uint32_t>(lastTime.systemCursorSize));

  if (!themeSet && cursor.theme) {
    setenv("XCURSOR_THEME", cursor.theme->c_str(), 0);
  }
  if (!sizeSet && cursor.size) {
    setenv("XCURSOR_SIZE", std::to_string(*cursor.size).c_str(), 0);
  }
}

bitoscope::gui_linux::GlfwWindowSystem expectedGlfwWindowSystemFromEnvironment() {
  const auto variable = [](const char* name) -> std::optional<std::string_view> {
    const char* value = std::getenv(name);
    return value != nullptr ? std::optional<std::string_view>(value) : std::nullopt;
  };
  return bitoscope::gui_linux::expectedGlfwWindowSystem({.xdgSessionType = variable("XDG_SESSION_TYPE"),
                                                         .waylandDisplay = variable("WAYLAND_DISPLAY"),
                                                         .display = variable("DISPLAY")});
}

float dpiScaleOf(GLFWwindow* window) {
  if (onWayland()) {
    return 1.0f;
  }
  float x = 1.0f;
  float y = 1.0f;
  glfwGetWindowContentScale(window, &x, &y);
  return x > 0.0f ? x : 1.0f;
}

WindowState& stateOf(GLFWwindow* window) {
  return *static_cast<WindowState*>(glfwGetWindowUserPointer(window));
}

bool isNormal(GLFWwindow* window) {
  return !stateOf(window).placement.fullScreen &&
         glfwGetWindowAttrib(window, GLFW_MAXIMIZED) == GLFW_FALSE &&
         glfwGetWindowAttrib(window, GLFW_ICONIFIED) == GLFW_FALSE;
}

void countEvent(GLFWwindow* window) {
  ++stateOf(window).events;
}

void onWindowPos(GLFWwindow* window, int x, int y) {
  countEvent(window);
  if (isNormal(window)) {
    stateOf(window).placement.normal.x = x;
    stateOf(window).placement.normal.y = y;
  }
}

void onWindowSize(GLFWwindow* window, int width, int height) {
  countEvent(window);
  const bool reportsSizeOfMaximized = stateOf(window).restoreSize.resizePending();
  if (width > 0 && height > 0 && isNormal(window) && !reportsSizeOfMaximized) {
    stateOf(window).placement.normal.width = width;
    stateOf(window).placement.normal.height = height;
  }
}

void onWindowMaximize(GLFWwindow* window, int maximized) {
  countEvent(window);
  WindowState& state = stateOf(window);
  if (state.placement.fullScreen) {
    return;
  }
  state.placement.maximized = maximized == GLFW_TRUE;
  if (maximized == GLFW_TRUE) {
    state.restoreSize.remember({state.placement.normal.width, state.placement.normal.height});
  } else if (onWayland()) {
    state.restoreSize.windowRestored();
  }
}

void applyRestoreSize(GLFWwindow* window, WindowState& state) {
  if (const std::optional<bitoscope::gui_linux::WindowSize> size = state.restoreSize.takeResize()) {
    glfwSetWindowSize(window, size->width, size->height);
  }
}

void onContentScale(GLFWwindow* window, float, float) {
  countEvent(window);
  stateOf(window).newDpiScale = dpiScaleOf(window);
}

void installEventCountersThatImGuiCallsOn(GLFWwindow* window) {
  glfwSetFramebufferSizeCallback(window, [](GLFWwindow* w, int, int) { countEvent(w); });
  glfwSetWindowIconifyCallback(window, [](GLFWwindow* w, int) { countEvent(w); });
  glfwSetWindowRefreshCallback(window, [](GLFWwindow* w) { countEvent(w); });
  glfwSetWindowCloseCallback(window, [](GLFWwindow* w) { countEvent(w); });
  glfwSetWindowFocusCallback(window, [](GLFWwindow* w, int) { countEvent(w); });
  glfwSetCursorEnterCallback(window, [](GLFWwindow* w, int) { countEvent(w); });
  glfwSetCursorPosCallback(window, [](GLFWwindow* w, double, double) { countEvent(w); });
  glfwSetMouseButtonCallback(window, [](GLFWwindow* w, int, int, int) { countEvent(w); });
  glfwSetScrollCallback(window, [](GLFWwindow* w, double, double) { countEvent(w); });
  glfwSetKeyCallback(window, [](GLFWwindow* w, int, int, int, int) { countEvent(w); });
  glfwSetCharCallback(window, [](GLFWwindow* w, unsigned int) { countEvent(w); });
}

std::vector<std::string> gVulkanBackendErrors;

void onVulkanBackendResult(VkResult result) {
  if (result != VK_SUCCESS) {
    gVulkanBackendErrors.push_back(
      std::format("Dear ImGui's Vulkan backend: call failed (VkResult {})", static_cast<int>(result)));
  }
}

class ImGuiVulkanBackend {
 public:
  explicit ImGuiVulkanBackend(VulkanDevice& device) : device_(device) {}

  std::expected<void, std::string> start() {
    bitoscope::gui::linux_platform::BackendFunctionLoader loader{
      &mappings_,
      [](const char* name, void* instance) { return vkGetInstanceProcAddr(static_cast<VkInstance>(instance), name); },
      device_.instance()};
    if (!ImGui_ImplVulkan_LoadFunctions(VK_API_VERSION_1_0, bitoscope::gui::linux_platform::loadBackendFunction,
                                        &loader)) {
      return std::unexpected(std::string("function needed by Dear ImGui's Vulkan backend is missing"));
    }
    ImGui_ImplVulkan_InitInfo init{};
    init.ApiVersion = VK_API_VERSION_1_0;
    init.Instance = device_.instance();
    init.PhysicalDevice = device_.physicalDevice();
    init.Device = device_.device();
    init.QueueFamily = device_.queueFamily();
    init.Queue = device_.queue();
    init.DescriptorPool = device_.descriptorPool();
    init.MinImageCount = device_.minImageCount();
    init.ImageCount = std::max(device_.imageCount(), device_.minImageCount());
    init.PipelineInfoMain.RenderPass = device_.renderPass();
    init.PipelineInfoMain.Subpass = 0;
    init.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    init.CheckVkResultFn = onVulkanBackendResult;
    ImGui_ImplVulkan_Init(&init);
    started_ = true;
    return {};
  }

  void stop() {
    if (std::exchange(started_, false)) bitoscope::gui::shutRendererBackendDown(ImGui_ImplVulkan_Shutdown);
  }

 private:
  VulkanDevice& device_;
  bitoscope::gui::linux_platform::PersistentMappings mappings_{{vkMapMemory, vkUnmapMemory, vkFreeMemory}};
  bool started_ = false;
};

void showError(const std::string& text) {
  std::fprintf(stderr, "bitoscope: %s\n", text.c_str());
}

std::optional<bitoscope::gui_prefs::ScreenRect> primaryWorkArea(std::optional<float> windowScale) {
  GLFWmonitor* monitor = glfwGetPrimaryMonitor();
  if (monitor == nullptr) {
    return std::nullopt;
  }
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
  glfwGetMonitorWorkarea(monitor, &x, &y, &width, &height);
  if (onWayland()) {
    float scale = 1.0f;
    float unused = 1.0f;
    glfwGetMonitorContentScale(monitor, &scale, &unused);
    const std::optional<bitoscope::gui_linux::LogicalSize> logical =
      bitoscope::gui_linux::waylandLogicalOutputSize(width, height, scale, windowScale);
    if (!logical) {
      return std::nullopt;
    }
    width = logical->width;
    height = logical->height;
  }
  if (width <= 0 || height <= 0) {
    return std::nullopt;
  }
  return bitoscope::gui_prefs::ScreenRect{x, y, x + width, y + height};
}

void drawAndPresent(GLFWwindow* window, WindowState& state, VulkanDevice& vulkan, GuiApp& app,
                    const DialogStage* dialog = nullptr);

void takePlatformNotes(GuiApp& app, ColorSchemeWatcher& colorScheme, LinuxPlatformServices& platform) {
  for (const std::string& line : colorScheme.takeNotes()) {
    app.logger().log(bitoscope::log::LogLevel::info, "gui", line);
  }
  for (const std::string& line : platform.takeNotes()) {
    app.logger().log(bitoscope::log::LogLevel::info, "gui", line);
  }
  for (const std::string& line : gGlfwErrors) {
    app.logger().log(bitoscope::log::LogLevel::warning, "gui", line);
  }
  gGlfwErrors.clear();
  for (const std::string& line : gVulkanBackendErrors) {
    app.logger().log(bitoscope::log::LogLevel::error, "gui", line);
  }
  gVulkanBackendErrors.clear();
}

class GraphicsRecovery {
 public:
  GraphicsRecovery(GLFWwindow* window, VulkanDevice& device, ImGuiVulkanBackend& backend,
                   VulkanWaveformRenderer& waveform, GuiApp& app)
      : window_(window), device_(device), backend_(backend), waveform_(waveform), app_(app) {}

  bool canDraw(WindowState& state) {
    std::string& problem = state.graphicsProblem;
    if (problem.empty()) return true;
    const auto now = std::chrono::steady_clock::now();
    if (now < nextTry_) {
      waitForEvents(state, kPause);
      return false;
    }
    nextTry_ = now + kBetweenTries;
    if (problem != logged_) {
      app_.logger().logf(bitoscope::log::LogLevel::error, "gui", "Graphics failed and is started anew: {}", problem);
      logged_ = problem;
    }
    app_.graphicsLost();
    waveform_.forgetDevice();
    if (!device_.releaseAllWithin(kLongestWait)) return false;
    backend_.stop();
    if (auto built = device_.rebuild(window_).and_then([this] { return backend_.start(); }); !built) {
      problem = built.error();
      return false;
    }
    app_.logger().logf(bitoscope::log::LogLevel::info, "gui", "Graphics works again: {}", device_.description());
    problem.clear();
    logged_.clear();
    return true;
  }

 private:
  static constexpr std::chrono::milliseconds kPause{50};
  static constexpr std::chrono::milliseconds kBetweenTries{1000};
  static constexpr std::chrono::milliseconds kLongestWait{100};

  GLFWwindow* window_;
  VulkanDevice& device_;
  ImGuiVulkanBackend& backend_;
  VulkanWaveformRenderer& waveform_;
  GuiApp& app_;
  std::chrono::steady_clock::time_point nextTry_{};
  std::string logged_;
};

bool canBeginFrame(WindowState& state, VulkanDevice& vulkan) {
  const auto slotIsFree = vulkan.frameSlotIsFree();
  if (!slotIsFree) {
    state.graphicsProblem = slotIsFree.error();
    return false;
  }
  state.pictureIsDue = !*slotIsFree;
  return *slotIsFree;
}

void renderFrame(GLFWwindow* window, WindowState& state, VulkanDevice& vulkan, GuiApp& app) {
  if (!state.graphics->canDraw(state)) {
    return;
  }
#ifdef BITOSCOPE_GUI_TEST_HOOK
  bitoscope::gui::TestHook* const hook = state.testHook;
  if (hook != nullptr) {
    hook->frameTimes().beginFrame(bitoscope::gui::steadyNs());
  }
#endif
  if (state.newDpiScale != 0) {
    app.setDpiScale(state.newDpiScale);
    state.newDpiScale = 0;
  }
  if (state.systemThemeChanged.exchange(false)) {
    app.systemThemeChanged();
  }
  BITOSCOPE_HOOK_STAMP(hook, AppBegin);
  if (!canBeginFrame(state, vulkan)) {
    return;
  }
  BITOSCOPE_HOOK_STAMP(hook, SlotWait);
  app.beginFrame();
  BITOSCOPE_HOOK_STAMP(hook, AppBegin);
  drawAndPresent(window, state, vulkan, app);
}

bool drawFrameInsidePumpBackground(GLFWwindow* window, WindowState& state, VulkanDevice& vulkan, GuiApp& app,
                                   const DialogStage& stage) {
  takeEvents(state);
  applyRestoreSize(window, state);
  if (!stage.open && glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS) {
    return false;
  }
  if (glfwWindowShouldClose(window) || gEndAskedBySystem || displayIsGone(state)) {
    return false;
  }
  int width = 0;
  int height = 0;
  glfwGetFramebufferSize(window, &width, &height);
  if (glfwGetWindowAttrib(window, GLFW_ICONIFIED) == GLFW_TRUE || width == 0 || height == 0) {
    return true;
  }
  if (!state.graphics->canDraw(state)) {
    return true;
  }
  if (canBeginFrame(state, vulkan)) {
    drawAndPresent(window, state, vulkan, app, &stage);
  }
  return true;
}

void drawDialogVeil(const DialogStage& stage) {
  const ImGuiViewport* viewport = ImGui::GetMainViewport();
  const ImVec2 max(viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y);
  ImDrawList* const draw = ImGui::GetForegroundDrawList();
  draw->AddRectFilled(viewport->Pos, max, ImGui::GetColorU32(ImGuiCol_ModalWindowDimBg));
  if (stage.open || stage.sinceAsked < kDialogNoteDelay) {
    return;
  }
  const char* const text = tr("Waiting for file dialog of desktop. Press Escape to go on without it.");
  const ImVec2 size = ImGui::CalcTextSize(text);
  const float margin = ImGui::GetFontSize();
  const ImVec2 at(std::round(viewport->GetCenter().x - size.x / 2), std::round(viewport->GetCenter().y - size.y / 2));
  draw->AddRectFilled(ImVec2(at.x - margin, at.y - margin), ImVec2(at.x + size.x + margin, at.y + size.y + margin),
                      ImGui::GetColorU32(ImGuiCol_PopupBg), ImGui::GetStyle().PopupRounding);
  draw->AddText(at, ImGui::GetColorU32(ImGuiCol_Text), text);
}

void drawAndPresent(GLFWwindow* window, WindowState& state, VulkanDevice& vulkan, GuiApp& app,
                    const DialogStage* dialog) {
  ImGui_ImplVulkan_NewFrame();
  ImGui_ImplGlfw_NewFrame();
#ifdef BITOSCOPE_GUI_TEST_HOOK
  bitoscope::gui::TestHook* const hook = dialog != nullptr ? nullptr : state.testHook;
  if (hook != nullptr) {
    hook->injectInput(ImGui::GetIO());
  }
#endif
  ImGui::NewFrame();
  state.paste->frameBegun();
  BITOSCOPE_HOOK_STAMP(hook, NewFrame);
  app.drawFrame();
  state.paste->frameDrawn();
  if (dialog != nullptr) {
    drawDialogVeil(*dialog);
  }
  BITOSCOPE_HOOK_STAMP(hook, Draw);
  ImGui::Render();
  BITOSCOPE_HOOK_STAMP(hook, Render);

  int width = 0;
  int height = 0;
  glfwGetFramebufferSize(window, &width, &height);
  const auto started = vulkan.beginFrame(static_cast<std::uint32_t>(std::max(width, 0)),
                                         static_cast<std::uint32_t>(std::max(height, 0)),
                                         app.clearColor());
  BITOSCOPE_HOOK_STAMP(hook, Acquire);
  if (!started) {
    state.graphicsProblem = started.error();
    return;
  }
  state.pictureIsDue = *started == VulkanDevice::FrameStart::NotTakenYet;
  if (*started == VulkanDevice::FrameStart::Recording) {
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), vulkan.commandBuffer());
#ifdef BITOSCOPE_GUI_TEST_HOOK
    if (hook != nullptr && hook->wantsScreenshot()) {
      vulkan.requestReadback();
    }
#endif
    BITOSCOPE_HOOK_STAMP(hook, Record);
    if (auto ended = vulkan.endFrame(); !ended) {
      state.graphicsProblem = ended.error();
      return;
    }
    BITOSCOPE_HOOK_STAMP(hook, Present);
  }
#ifdef BITOSCOPE_GUI_TEST_HOOK
  if (hook != nullptr) {
    if (hook->wantsScreenshot()) hook->frameTimes().discardRound();
    hook->answerQuery([&vulkan] { return vulkan.takeReadback(); });
    hook->finishFrame();
    if (hook->quitRequested()) {
      state.hookQuit = true;
    }
    if (hook->takeCloseRequest()) {
      glfwSetWindowShouldClose(window, GLFW_TRUE);
    }
  }
#endif
}

enum class LoopEnd { Closed, DisplayGone };

constexpr std::chrono::milliseconds kLongestWithoutDisplay{3000};

LoopEnd runFrames(GLFWwindow* window, WindowState& state, VulkanDevice& vulkan, GuiApp& app,
                  ColorSchemeWatcher& colorScheme, LinuxPlatformServices& platform) {
  const HangUpWatch endsWithoutDisplay(state.display->socket(), kLongestWithoutDisplay, [] {
    if (bitoscope::gui_events::anyWriteIsUnfinished()) return false;
    showError("Display is gone and window did not end by itself: bitoscope ends, captures not saved are lost.");
    std::_Exit(1);
  });
  LoopEnd end = LoopEnd::Closed;
  std::uint64_t eventsSeen = state.events;
  bitoscope::gui_frame_pacing::FrameLoopHooks hooks;
  hooks.handleEvents = [window, &state] {
#ifdef BITOSCOPE_GUI_TEST_HOOK
    if (state.testHook != nullptr) state.testHook->frameTimes().beginRound(bitoscope::gui::steadyNs());
#endif
    takeEvents(state);
    applyRestoreSize(window, state);
  };
  hooks.closeRequested = [window, &state, &app, &end] {
    if (displayIsGone(state)) {
      end = LoopEnd::DisplayGone;
      return true;
    }
#ifdef BITOSCOPE_GUI_TEST_HOOK
    if (std::exchange(state.hookQuit, false)) {
      app.requestAppEnd();
    }
#endif
    if (gEndAskedBySystem.exchange(false)) {
      app.requestAppEnd();
    }
    if (glfwWindowShouldClose(window) == GLFW_TRUE) {
      glfwSetWindowShouldClose(window, GLFW_FALSE);
      app.requestAppClose();
    }
    return app.closeConfirmed();
  };
  hooks.observeWindow = [&] {
    bitoscope::gui_frame_pacing::WindowObservation observed;
    observed.iconified = glfwGetWindowAttrib(window, GLFW_ICONIFIED) == GLFW_TRUE;
    glfwGetFramebufferSize(window, &observed.framebufferWidth, &observed.framebufferHeight);
    observed.eventsHandled = state.events != eventsSeen;
    eventsSeen = state.events;
    observed.changePending = state.newDpiScale != 0 || state.systemThemeChanged.load() || state.pictureIsDue;
#ifdef BITOSCOPE_GUI_TEST_HOOK
    observed.testHookBusy = state.testHook != nullptr && state.testHook->busy();
#endif
    return observed;
  };
  hooks.pumpBackground = [&] {
    takePlatformNotes(app, colorScheme, platform);
    bitoscope::gui_frame_pacing::AppObservation observed;
    observed.backgroundChanged = app.pumpBackground();
    observed.captureRunning = app.captureRunning();
    observed.captureAdvanced = app.captureAdvanced();
    observed.asyncWorkInFlight = app.asyncWorkInFlight();
    observed.uiNeedsMore = app.wantsMoreFrames();
    observed.reduceIdleFrameRate = app.reduceIdleFrameRate();
    return observed;
  };
  std::string shownTitle = kWindowTitle;
  hooks.drawFrame = [&] {
    renderFrame(window, state, vulkan, app);
    if (std::string title = app.windowTitle(kWindowTitle); title != shownTitle) {
      glfwSetWindowTitle(window, title.c_str());
      shownTitle = std::move(title);
    }
  };
  hooks.wait = [&state](std::uint32_t timeoutMs) {
#ifdef BITOSCOPE_GUI_TEST_HOOK
    if (state.testHook != nullptr) state.testHook->frameTimes().endRound(bitoscope::gui::steadyNs());
#endif
    waitForEvents(state, std::chrono::milliseconds(timeoutMs));
  };
  hooks.nowMs = [] {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                        std::chrono::steady_clock::now().time_since_epoch())
                                        .count());
  };
  const EndsOnTerminationSignals endsOnTerminationSignals;
  bitoscope::gui_frame_pacing::FrameLoop(std::move(hooks)).run();
  return end;
}

void skipLibdecorPluginThatCanHangGlfwInit() { setenv("LIBDECOR_PLUGIN_DIR", "/dev/null", 0); }

void setEnvironmentBeforeThreadsAndGlfwInit(const bitoscope::gui_prefs::Preferences& lastTime) {
  if (expectedGlfwWindowSystemFromEnvironment() != bitoscope::gui_linux::GlfwWindowSystem::Wayland) return;
  applyWaylandCursorThemeWorkaround(lastTime);
  if (bitoscope::gui::linux_platform::compositorDrawsWindowFrames()) skipLibdecorPluginThatCanHangGlfwInit();
}

void trackSizeThatWaylandDoesNotReport(WindowState& state, bitoscope::gui_linux::WindowSize size) {
  state.restoreSize.remember(size);
  state.placement.normal.width = size.width;
  state.placement.normal.height = size.height;
}

[[noreturn]] void exitWhileThreadsMayStillRun(int code) { std::_Exit(code); }

}

int main() {
  const std::filesystem::path configDir =
    bitoscope::gui::linux_platform::configDirectoryFromEnvironment();
  std::filesystem::path preferencesFile = configDir.empty() ? configDir : configDir / "preferences.json";
#ifdef BITOSCOPE_GUI_TEST_HOOK
  const bitoscope::gui_test_input::PreferencesChoice preferencesChoice =
    bitoscope::gui::TestHook::choosePreferencesFile(preferencesFile);
  const bool preferencesOverridden = preferencesChoice.file != preferencesFile;
  preferencesFile = preferencesChoice.file;
  const std::string preferencesNote = preferencesChoice.note;
#endif
  bitoscope::gui_prefs::StartupPreferences startup;
  if (!preferencesFile.empty()) {
    startup = bitoscope::gui_prefs::loadPreferencesOrDefaults(preferencesFile);
  }
  setEnvironmentBeforeThreadsAndGlfwInit(startup.preferences);

  WindowState state;
  bitoscope::gui_linux::WakeGate wake([] { glfwPostEmptyEvent(); });
  ColorSchemeWatcher colorScheme([&state, &wake] {
    state.systemThemeChanged = true;
    wake.wake();
  });

  colorScheme.assume(startup.preferences.systemThemeDark ? bitoscope::gui_linux::ColorScheme::PreferDark
                                                         : bitoscope::gui_linux::ColorScheme::NoPreference);

  glfwSetErrorCallback(onGlfwError);
  if (glfwInit() == GLFW_FALSE) {
    showError("GLFW could not be started (no Wayland or X11 display?); see GLFW error above.");
    return 1;
  }
  if (glfwVulkanSupported() == GLFW_FALSE) {
    showError("No Vulkan loader or no Vulkan driver was found (GLFW: glfwVulkanSupported).");
    glfwTerminate();
    return 1;
  }
  const bool wayland = onWayland();
  const bitoscope::gui_prefs::WindowSystem windowSystem =
    wayland ? bitoscope::gui_prefs::WindowSystem::Wayland : bitoscope::gui_prefs::WindowSystem::X11;

  std::optional<bitoscope::gui_prefs::WindowPlacement> placement;
  if (auto saved = startup.preferences.windowPlacements.find(windowSystem);
      saved != startup.preferences.windowPlacements.end()) {
    placement = saved->second;
  }
  std::string placementNote;
  if (placement) {
    if (auto note = bitoscope::gui_prefs::placementRejectionNote(
          *placement, bitoscope::gui::linux_platform::monitorWorkAreas())) {
      placementNote = *note;
      placement.reset();
    }
  }

  glfwDefaultWindowHints();
  glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
  glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
  glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_FALSE);
  glfwWindowHint(GLFW_AUTO_ICONIFY, GLFW_FALSE);
  glfwWindowHintString(GLFW_WAYLAND_APP_ID, "bitoscope");
  glfwWindowHintString(GLFW_X11_CLASS_NAME, "bitoscope");
  glfwWindowHintString(GLFW_X11_INSTANCE_NAME, "bitoscope");
  int defaultWidth = kInitialWidth;
  int defaultHeight = kInitialHeight;
  if (!wayland) {
    float scale = 1.0f;
    float unused = 1.0f;
    if (GLFWmonitor* primary = glfwGetPrimaryMonitor()) {
      glfwGetMonitorContentScale(primary, &scale, &unused);
    }
    defaultWidth = static_cast<int>(std::lround(kInitialWidth * scale));
    defaultHeight = static_cast<int>(std::lround(kInitialHeight * scale));
  }
  const std::optional<bitoscope::gui_prefs::ScreenRect> work = primaryWorkArea(std::nullopt);
  const bitoscope::gui_prefs::WindowRectPlan rectPlan =
    bitoscope::gui_prefs::windowRectPlan(placement, work, defaultWidth, defaultHeight);
  if (!wayland && (rectPlan.hasPosition || work)) {
    glfwWindowHint(GLFW_POSITION_X, rectPlan.left);
    glfwWindowHint(GLFW_POSITION_Y, rectPlan.top);
  }
  if (placement) {
    glfwWindowHint(GLFW_MAXIMIZED, placement->maximized ? GLFW_TRUE : GLFW_FALSE);
  }
  GLFWwindow* window =
    glfwCreateWindow(rectPlan.width, rectPlan.height, kWindowTitle, nullptr, nullptr);
  if (window == nullptr) {
    showError("Window could not be created (glfwCreateWindow); see GLFW error above.");
    glfwTerminate();
    return 1;
  }
  glfwSetWindowUserPointer(window, &state);
  glfwGetWindowSize(window, &state.placement.normal.width, &state.placement.normal.height);
  if (!wayland) {
    glfwGetWindowPos(window, &state.placement.normal.x, &state.placement.normal.y);
  }
  state.placement.maximized = placement && placement->maximized;
  state.restoreSize.remember({state.placement.normal.width, state.placement.normal.height});
  glfwSetWindowPosCallback(window, onWindowPos);
  glfwSetWindowSizeCallback(window, onWindowSize);
  glfwSetWindowMaximizeCallback(window, onWindowMaximize);
  glfwSetWindowContentScaleCallback(window, onContentScale);
  installEventCountersThatImGuiCallsOn(window);
  wake.open();

  bool readableSwapchain = false;
#ifdef BITOSCOPE_GUI_TEST_HOOK
  readableSwapchain = bitoscope::gui::TestHook::requested();
#endif
  auto vulkan = VulkanDevice::create(window, readableSwapchain);
  if (!vulkan) {
    showError(std::format("Vulkan could not be started: {}", vulkan.error()));
    glfwDestroyWindow(window);
    wake.close();
    glfwTerminate();
    return 1;
  }
  VulkanDevice& device = **vulkan;

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiVulkanBackend backend(device);
  if (auto started = backend.start(); !started) {
    showError(std::format("Vulkan could not be started: {}", started.error()));
    ImGui::DestroyContext();
    vulkan->reset();
    glfwDestroyWindow(window);
    wake.close();
    glfwTerminate();
    return 1;
  }

  const bool startFullScreen = startup.preferences.fullScreen;
  std::optional<VulkanWaveformRenderer> waveform(std::in_place, device);
  LinuxPlatformServices platform(window, device, &state.placement, colorScheme, &*waveform);
#ifdef BITOSCOPE_GUI_TEST_HOOK
  platform.setPreferencesFile(preferencesFile);
#endif
  GuiApp app(platform, std::move(startup));
  app.setWakeCallback([&wake] { wake.wake(); });
  GraphicsRecovery graphics(window, device, backend, *waveform, app);
  state.graphics = &graphics;
  platform.setDialogPump(
    [&](const DialogStage& stage) { return drawFrameInsidePumpBackground(window, state, device, app, stage); });
  app.logger().logf(bitoscope::log::LogLevel::info, "gui", "Window system: {} (GLFW {}); Vulkan device: {}",
                    wayland ? "Wayland" : "X11", glfwGetVersionString(), device.description());
  if (!wayland) {
    for (const std::string& problem :
         bitoscope::gui::linux_platform::setX11WindowIcon(
           window, platform.executableDirectory() / "assets" / "app_icon")) {
      app.logger().log(bitoscope::log::LogLevel::warning, "gui", problem);
    }
  }
  if (!placementNote.empty()) {
    app.logger().log(bitoscope::log::LogLevel::warning, "gui", placementNote);
  }
#ifdef BITOSCOPE_GUI_TEST_HOOK
  if (!preferencesNote.empty()) {
    app.logger().log(preferencesOverridden ? bitoscope::log::LogLevel::info : bitoscope::log::LogLevel::warning, "gui",
                     preferencesNote);
  }
#endif
  app.configure(dpiScaleOf(window));
  ImGui_ImplGlfw_InitForVulkan(window, true);
  bitoscope::gui::linux_platform::ClipboardThread clipboard(
    wayland ? bitoscope::gui::linux_platform::makeWaylandClipboard(glfwGetWaylandDisplay())
            : bitoscope::gui::linux_platform::makeX11Clipboard(),
    [&app](const std::string& line) { app.logger().log(bitoscope::log::LogLevel::warning, "gui", line); });
  std::optional<bitoscope::gui_clipboard::PasteIntoField> pasteInsteadOfGlfwClipboard(std::in_place, clipboard,
                                                                                      [&wake] { wake.wake(); });
  state.paste = &*pasteInsteadOfGlfwClipboard;

#ifdef BITOSCOPE_GUI_TEST_HOOK
  std::unique_ptr<bitoscope::gui::TestHook> testHook = bitoscope::gui::TestHook::start(
    app, [&wake] { wake.wake(); },
    {.apply = [window, &device](bitoscope::gui_test_input::PresentModeRequest request)
       -> std::expected<std::string, std::string> {
       int width = 0;
       int height = 0;
       glfwGetFramebufferSize(window, &width, &height);
       if (auto set = device.setVsync(request == bitoscope::gui_test_input::PresentModeRequest::Normal,
                                      static_cast<std::uint32_t>(std::max(width, 0)),
                                      static_cast<std::uint32_t>(std::max(height, 0)));
           !set) {
         return std::unexpected(set.error());
       }
       return device.presentModeName();
     },
     .current = [&device] { return device.presentModeName(); }});
  if (testHook) {
    state.testHook = testHook.get();
    platform.setTestDialogAnswers(&testHook->dialogAnswers(), [&app](std::string_view message) {
      app.logger().log(bitoscope::log::LogLevel::info, "gui", std::string(message));
      std::fprintf(stderr, "bitoscope: %.*s\n", static_cast<int>(message.size()), message.data());
    });
    device.setSubmitStamp([&state] {
      if (state.testHook != nullptr) {
        state.testHook->frameTimes().endPhase(bitoscope::gui_test_input::FramePhase::Submit,
                                              bitoscope::gui::steadyNs());
      }
    });
  }
#endif

  glfwShowWindow(window);
  if (wayland) {
    float windowScale = 1.0f;
    float unused = 1.0f;
    glfwGetWindowContentScale(window, &windowScale, &unused);
    if (const auto fine = primaryWorkArea(windowScale)) {
      const bitoscope::gui_prefs::WindowRectPlan finePlan =
        bitoscope::gui_prefs::windowRectPlan(placement, fine, defaultWidth, defaultHeight);
      if (finePlan.width != rectPlan.width || finePlan.height != rectPlan.height) {
        trackSizeThatWaylandDoesNotReport(state, {finePlan.width, finePlan.height});
        if (!(placement && placement->maximized)) {
          glfwSetWindowSize(window, finePlan.width, finePlan.height);
        }
      }
    }
  }
  if (startFullScreen) {
    platform.setFullScreen(true);
  }

  const WaylandConnection display(wayland ? glfwGetWaylandDisplay() : nullptr);
  state.display = &display;
  const LoopEnd end = runFrames(window, state, device, app, colorScheme, platform);
  if (end == LoopEnd::DisplayGone) {
    showError("Display is gone (connection to Wayland ended): bitoscope ends, captures not saved are lost.");
  }

#ifdef BITOSCOPE_GUI_TEST_HOOK
  state.testHook = nullptr;
  platform.setTestDialogAnswers(nullptr, {});
  testHook.reset();
#endif

  app.shutdown();
  app.setWakeCallback({});
  waveform.reset();
  const bool displayGone = end == LoopEnd::DisplayGone;
  const bool handingBackWouldHang = displayGone || !device.releaseAllWithin(kLongestWaitAtEnd);
  if (handingBackWouldHang) exitWhileThreadsMayStillRun(displayGone ? 1 : 0);
  state.paste = nullptr;
  pasteInsteadOfGlfwClipboard.reset();
  backend.stop();
  ImGui_ImplGlfw_Shutdown();
  ImGui::DestroyContext();
  vulkan->reset();
  glfwDestroyWindow(window);
  clipboard.handTextOverNowThatWindowIsGone();
  wake.close();
  glfwTerminate();
  exitWhileThreadsMayStillRun(0);
}
