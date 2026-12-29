/*
 * SPDX-License-Identifier: MIT
 */

#include "wayland_clipboard.h"

#include "dynamic_library.h"

#include <fcntl.h>
#include <wayland-client.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <map>
#include <string_view>
#include <utility>

namespace bitoscope::gui::linux_platform {

namespace {

struct WaylandLibrary {
  decltype(&wl_display_create_queue) createQueue = nullptr;
  decltype(&wl_event_queue_destroy) destroyQueue = nullptr;
  decltype(&wl_display_prepare_read_queue) prepareRead = nullptr;
  decltype(&wl_display_read_events) readEvents = nullptr;
  decltype(&wl_display_cancel_read) cancelRead = nullptr;
  decltype(&wl_display_dispatch_queue_pending) dispatchPending = nullptr;
  decltype(&wl_display_flush) flush = nullptr;
  decltype(&wl_display_get_fd) getFd = nullptr;
  decltype(&wl_proxy_create_wrapper) createWrapper = nullptr;
  decltype(&wl_proxy_wrapper_destroy) destroyWrapper = nullptr;
  decltype(&wl_proxy_set_queue) setQueue = nullptr;
  decltype(&wl_proxy_marshal_flags) request = nullptr;
  decltype(&wl_proxy_add_listener) addListener = nullptr;
  decltype(&wl_proxy_destroy) destroy = nullptr;
  const wl_interface* registry = nullptr;
  const wl_interface* seat = nullptr;
  const wl_interface* keyboard = nullptr;
  const wl_interface* pointer = nullptr;
  const wl_interface* dataDeviceManager = nullptr;
  const wl_interface* dataDevice = nullptr;
  const wl_interface* dataSource = nullptr;
};

std::optional<WaylandLibrary> loadWayland() {
  void* const library = dlopen("libwayland-client.so.0", RTLD_LAZY | RTLD_LOCAL);
  if (library == nullptr) return std::nullopt;
  WaylandLibrary w;
  const bool complete =
    resolve(library, "wl_display_create_queue", w.createQueue) &&
    resolve(library, "wl_event_queue_destroy", w.destroyQueue) &&
    resolve(library, "wl_display_prepare_read_queue", w.prepareRead) &&
    resolve(library, "wl_display_read_events", w.readEvents) &&
    resolve(library, "wl_display_cancel_read", w.cancelRead) &&
    resolve(library, "wl_display_dispatch_queue_pending", w.dispatchPending) &&
    resolve(library, "wl_display_flush", w.flush) && resolve(library, "wl_display_get_fd", w.getFd) &&
    resolve(library, "wl_proxy_create_wrapper", w.createWrapper) &&
    resolve(library, "wl_proxy_wrapper_destroy", w.destroyWrapper) &&
    resolve(library, "wl_proxy_set_queue", w.setQueue) && resolve(library, "wl_proxy_marshal_flags", w.request) &&
    resolve(library, "wl_proxy_add_listener", w.addListener) && resolve(library, "wl_proxy_destroy", w.destroy) &&
    resolve(library, "wl_registry_interface", w.registry) && resolve(library, "wl_seat_interface", w.seat) &&
    resolve(library, "wl_keyboard_interface", w.keyboard) && resolve(library, "wl_pointer_interface", w.pointer) &&
    resolve(library, "wl_data_device_manager_interface", w.dataDeviceManager) &&
    resolve(library, "wl_data_device_interface", w.dataDevice) &&
    resolve(library, "wl_data_source_interface", w.dataSource);
  return complete ? std::optional(w) : std::nullopt;
}

constexpr char kTextType[] = "text/plain;charset=utf-8";
constexpr char kGone[] = "Wayland connection is gone";
constexpr std::uint32_t kProtocolVersion = 1;

template <typename T>
wl_proxy* proxyOf(T* object) {
  return reinterpret_cast<wl_proxy*>(object);
}

class WaylandClipboard final : public ClipboardConnection {
 public:
  explicit WaylandClipboard(wl_display* display) : display_(display) {}

  ~WaylandClipboard() override {
    if (queue_ == nullptr) return;
    if (readPrepared_) w_.cancelRead(display_);
    for (const auto& [offer, hasText] : offers_) w_.destroy(offer);
    for (wl_proxy* each : {dragOffer_, selection_, source_, pointer_, keyboard_, device_, manager_, seat_, registry_}) {
      if (each != nullptr) w_.destroy(each);
    }
    w_.flush(display_);
    w_.destroyQueue(queue_);
  }

  std::expected<void, std::string> open() override {
    const std::optional<WaylandLibrary> loaded = loadWayland();
    if (!loaded) return std::unexpected(std::string("libwayland-client.so.0 is missing or too old"));
    w_ = *loaded;
    queue_ = w_.createQueue(display_);
    if (queue_ == nullptr) return std::unexpected(std::string("Wayland gave no event queue"));
    auto* const wrapper = static_cast<wl_proxy*>(w_.createWrapper(display_));
    if (wrapper == nullptr) return std::unexpected(std::string("Wayland gave no wrapper of display"));
    w_.setQueue(wrapper, queue_);
    registry_ = w_.request(wrapper, WL_DISPLAY_GET_REGISTRY, w_.registry, kProtocolVersion, 0, nullptr);
    w_.destroyWrapper(wrapper);
    if (registry_ == nullptr) return std::unexpected(std::string("Wayland gave no registry"));
    static const wl_registry_listener listener = [] {
      wl_registry_listener l{};
      l.global = [](void* self, wl_registry*, std::uint32_t name, const char* interface, std::uint32_t) {
        of(self).announced(name, interface);
      };
      l.global_remove = [](void*, wl_registry*, std::uint32_t) {};
      return l;
    }();
    listen(registry_, listener);
    return {};
  }

  void read(Answer answer) override {
    if (source_ != nullptr) return answer(*offered_);
    std::array<int, 2> ends{};
    if (selection_ == nullptr || pipe2(ends.data(), O_CLOEXEC) != 0) return answer(std::nullopt);
    UniqueFd from(ends[0]);
    const UniqueFd to(ends[1]);
    fcntl(from.get(), F_SETFL, O_NONBLOCK);
    w_.request(selection_, WL_DATA_OFFER_RECEIVE, nullptr, kProtocolVersion, 0, kTextType, to.get());
    w_.flush(display_);
    reading_ = Reading{.from = std::move(from), .text = {}, .answer = std::move(answer)};
  }

  void write(std::string text) override {
    if (device_ == nullptr) return;
    static const wl_data_source_listener listener = [] {
      wl_data_source_listener l{};
      l.target = [](void*, wl_data_source*, const char*) {};
      l.send = [](void* self, wl_data_source* source, const char*, int fd) {
        of(self).textAsked(proxyOf(source), UniqueFd(fd));
      };
      l.cancelled = [](void* self, wl_data_source* source) { of(self).replaced(proxyOf(source)); };
      return l;
    }();
    wl_proxy* const source = w_.request(manager_, WL_DATA_DEVICE_MANAGER_CREATE_DATA_SOURCE, w_.dataSource,
                                        kProtocolVersion, 0, nullptr);
    if (source == nullptr) return;
    listen(source, listener);
    w_.request(source, WL_DATA_SOURCE_OFFER, nullptr, kProtocolVersion, 0, kTextType);
    w_.request(device_, WL_DATA_DEVICE_SET_SELECTION, nullptr, kProtocolVersion, 0, source, inputSerial_);
    if (source_ != nullptr) destroySource(source_);
    source_ = source;
    offered_ = std::make_shared<const std::string>(std::move(text));
  }

  void beforeWait(std::vector<pollfd>& waitFor) override {
    do {
      readPrepared_ = w_.prepareRead(display_, queue_) == 0;
    } while (!readPrepared_ && w_.dispatchPending(display_, queue_) >= 0);
    const bool allSent = w_.flush(display_) >= 0 || errno != EAGAIN;
    const short events = allSent ? POLLIN : POLLIN | POLLOUT;
    waitFor.push_back({.fd = w_.getFd(display_), .events = events, .revents = 0});
    if (reading_) waitFor.push_back({.fd = reading_->from.get(), .events = POLLIN, .revents = 0});
    for (const Writing& each : writing_) waitFor.push_back({.fd = each.to.get(), .events = POLLOUT, .revents = 0});
  }

  std::expected<void, std::string> afterWait(std::span<const pollfd> waited) override {
    bool lost = !std::exchange(readPrepared_, false);
    if (lost) return std::unexpected(std::string(kGone));
    const auto leaveEventsToThreadOfWindow = [this] { w_.cancelRead(display_); };
    if ((waited[0].revents & (POLLHUP | POLLERR)) != 0) {
      leaveEventsToThreadOfWindow();
      lost = true;
    } else if ((waited[0].revents & POLLIN) != 0) {
      lost = w_.readEvents(display_) < 0;
    } else {
      leaveEventsToThreadOfWindow();
    }
    std::size_t next = 1;
    if (reading_ && waited[next++].revents != 0) readPiece();
    for (Writing& each : writing_) {
      if (waited[next++].revents != 0) writePiece(each);
    }
    std::erase_if(writing_, [](const Writing& each) { return each.to.get() < 0; });
    lost = w_.dispatchPending(display_, queue_) < 0 || lost;
    return lost ? std::unexpected(std::string(kGone)) : std::expected<void, std::string>{};
  }

 private:
  struct Reading {
    UniqueFd from;
    std::string text;
    Answer answer;
  };
  struct Writing {
    UniqueFd to;
    std::shared_ptr<const std::string> text;
    std::size_t done = 0;
  };

  static WaylandClipboard& of(void* self) { return *static_cast<WaylandClipboard*>(self); }

  template <typename Listener>
  void listen(wl_proxy* object, const Listener& listener) {
    using Handler = void (*)();
    w_.addListener(object, reinterpret_cast<Handler*>(const_cast<Listener*>(&listener)), this);
  }

  void announced(std::uint32_t name, std::string_view interface) {
    const auto bind = [&](const wl_interface* wanted) {
      return w_.request(registry_, WL_REGISTRY_BIND, wanted, kProtocolVersion, 0, name, wanted->name,
                        kProtocolVersion, nullptr);
    };
    if (seat_ == nullptr && interface == w_.seat->name) {
      seat_ = bind(w_.seat);
      listenToSeat();
    } else if (manager_ == nullptr && interface == w_.dataDeviceManager->name) {
      manager_ = bind(w_.dataDeviceManager);
    }
    if (device_ == nullptr && seat_ != nullptr && manager_ != nullptr) {
      device_ = w_.request(manager_, WL_DATA_DEVICE_MANAGER_GET_DATA_DEVICE, w_.dataDevice, kProtocolVersion, 0,
                           nullptr, seat_);
      listenToDevice();
    }
  }

  void listenToSeat() {
    static const wl_seat_listener listener = [] {
      wl_seat_listener l{};
      l.capabilities = [](void* self, wl_seat*, std::uint32_t can) { of(self).seatCan(can); };
      return l;
    }();
    listen(seat_, listener);
  }

  void seatCan(std::uint32_t capabilities) {
    if ((capabilities & WL_SEAT_CAPABILITY_KEYBOARD) != 0 && keyboard_ == nullptr) listenToKeyboard();
    if ((capabilities & WL_SEAT_CAPABILITY_POINTER) != 0 && pointer_ == nullptr) listenToPointer();
  }

  void listenToKeyboard() {
    static const wl_keyboard_listener listener = [] {
      wl_keyboard_listener l{};
      l.keymap = [](void*, wl_keyboard*, std::uint32_t, int fd, std::uint32_t) { const UniqueFd unused(fd); };
      l.enter = [](void* self, wl_keyboard*, std::uint32_t serial, wl_surface*, wl_array*) {
        of(self).inputSerial_ = serial;
      };
      l.leave = [](void*, wl_keyboard*, std::uint32_t, wl_surface*) {};
      l.key = [](void* self, wl_keyboard*, std::uint32_t serial, std::uint32_t, std::uint32_t, std::uint32_t) {
        of(self).inputSerial_ = serial;
      };
      l.modifiers = [](void*, wl_keyboard*, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t,
                       std::uint32_t) {};
      return l;
    }();
    keyboard_ = w_.request(seat_, WL_SEAT_GET_KEYBOARD, w_.keyboard, kProtocolVersion, 0, nullptr);
    listen(keyboard_, listener);
  }

  void listenToPointer() {
    static const wl_pointer_listener listener = [] {
      wl_pointer_listener l{};
      l.enter = [](void*, wl_pointer*, std::uint32_t, wl_surface*, wl_fixed_t, wl_fixed_t) {};
      l.leave = [](void*, wl_pointer*, std::uint32_t, wl_surface*) {};
      l.motion = [](void*, wl_pointer*, std::uint32_t, wl_fixed_t, wl_fixed_t) {};
      l.button = [](void* self, wl_pointer*, std::uint32_t serial, std::uint32_t, std::uint32_t, std::uint32_t) {
        of(self).inputSerial_ = serial;
      };
      l.axis = [](void*, wl_pointer*, std::uint32_t, std::uint32_t, wl_fixed_t) {};
      return l;
    }();
    pointer_ = w_.request(seat_, WL_SEAT_GET_POINTER, w_.pointer, kProtocolVersion, 0, nullptr);
    listen(pointer_, listener);
  }

  void listenToDevice() {
    static const wl_data_device_listener listener = [] {
      wl_data_device_listener l{};
      l.data_offer = [](void* self, wl_data_device*, wl_data_offer* offer) { of(self).offered(proxyOf(offer)); };
      l.enter = [](void* self, wl_data_device*, std::uint32_t serial, wl_surface*, wl_fixed_t, wl_fixed_t,
                   wl_data_offer* offer) { of(self).dragEntered(serial, proxyOf(offer)); };
      l.leave = [](void* self, wl_data_device*) { of(self).setOffer(of(self).dragOffer_, nullptr); };
      l.motion = [](void* self, wl_data_device*, std::uint32_t, wl_fixed_t, wl_fixed_t) {
        of(self).refuseDragThatGlfwHasAccepted();
      };
      l.drop = [](void* self, wl_data_device*) { of(self).setOffer(of(self).dragOffer_, nullptr); };
      l.selection = [](void* self, wl_data_device*, wl_data_offer* offer) { of(self).selected(proxyOf(offer)); };
      return l;
    }();
    listen(device_, listener);
  }

  void offered(wl_proxy* offer) {
    static const wl_data_offer_listener listener = [] {
      wl_data_offer_listener l{};
      l.offer = [](void* self, wl_data_offer* offer, const char* type) {
        if (std::strcmp(type, kTextType) == 0) of(self).offers_[proxyOf(offer)] = true;
      };
      return l;
    }();
    offers_[offer] = false;
    listen(offer, listener);
  }

  void setOffer(wl_proxy*& place, wl_proxy* offer) {
    if (place != nullptr) destroyOffer(place);
    place = offer;
  }

  void destroyOffer(wl_proxy* offer) {
    w_.request(offer, WL_DATA_OFFER_DESTROY, nullptr, kProtocolVersion, WL_MARSHAL_FLAG_DESTROY);
  }

  void destroySource(wl_proxy* source) {
    w_.request(source, WL_DATA_SOURCE_DESTROY, nullptr, kProtocolVersion, WL_MARSHAL_FLAG_DESTROY);
  }

  void selected(wl_proxy* offer) {
    const auto found = offers_.find(offer);
    const bool hasText = found != offers_.end() && found->second;
    if (found != offers_.end()) offers_.erase(found);
    if (offer != nullptr && !hasText) destroyOffer(offer);
    setOffer(selection_, hasText ? offer : nullptr);
  }

  void dragEntered(std::uint32_t serial, wl_proxy* offer) {
    offers_.erase(offer);
    setOffer(dragOffer_, offer);
    dragSerial_ = serial;
    refuseDragThatGlfwHasAccepted();
  }

  void refuseDragThatGlfwHasAccepted() {
    if (dragOffer_ == nullptr) return;
    constexpr const char* noType = nullptr;
    w_.request(dragOffer_, WL_DATA_OFFER_ACCEPT, nullptr, kProtocolVersion, 0, dragSerial_, noType);
  }

  void textAsked(wl_proxy* source, UniqueFd to) {
    if (source != source_) return;
    fcntl(to.get(), F_SETFL, O_NONBLOCK);
    writing_.push_back({.to = std::move(to), .text = offered_});
  }

  void replaced(wl_proxy* source) {
    destroySource(source);
    if (source != source_) return;
    source_ = nullptr;
    offered_.reset();
  }

  void readPiece() {
    std::array<char, 4096> piece;
    const ssize_t got = ::read(reading_->from.get(), piece.data(), piece.size());
    if (got < 0 && (errno == EAGAIN || errno == EINTR)) return;
    if (got > 0) {
      reading_->text.append(piece.data(), static_cast<std::size_t>(got));
      if (reading_->text.size() < gui_clipboard::kLongestPaste) return;
    }
    const Reading done = std::move(*reading_);
    reading_.reset();
    done.answer(got < 0 ? std::nullopt : std::optional(done.text));
  }

  void writePiece(Writing& writing) {
    const std::string_view left = std::string_view(*writing.text).substr(writing.done);
    const ssize_t put = ::write(writing.to.get(), left.data(), left.size());
    if (put < 0 && (errno == EAGAIN || errno == EINTR)) return;
    if (put >= 0) writing.done += static_cast<std::size_t>(put);
    if (put < 0 || writing.done == writing.text->size()) writing.to = UniqueFd();
  }

  wl_display* display_;
  WaylandLibrary w_;
  wl_event_queue* queue_ = nullptr;
  bool readPrepared_ = false;
  wl_proxy* registry_ = nullptr;
  wl_proxy* seat_ = nullptr;
  wl_proxy* keyboard_ = nullptr;
  wl_proxy* pointer_ = nullptr;
  wl_proxy* manager_ = nullptr;
  wl_proxy* device_ = nullptr;
  wl_proxy* source_ = nullptr;
  wl_proxy* selection_ = nullptr;
  wl_proxy* dragOffer_ = nullptr;
  std::uint32_t dragSerial_ = 0;
  std::uint32_t inputSerial_ = 0;
  std::map<wl_proxy*, bool> offers_;
  std::shared_ptr<const std::string> offered_;
  std::optional<Reading> reading_;
  std::vector<Writing> writing_;
};

}

std::unique_ptr<ClipboardConnection> makeWaylandClipboard(wl_display* display) {
  return std::make_unique<WaylandClipboard>(display);
}

}
