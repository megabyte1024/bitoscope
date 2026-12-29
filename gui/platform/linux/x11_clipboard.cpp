/*
 * SPDX-License-Identifier: MIT
 */

#include "x11_clipboard.h"

#include "dynamic_library.h"

#include <xcb/xcb.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <string_view>
#include <utility>

namespace bitoscope::gui::linux_platform {

namespace {

struct Xcb {
  decltype(&xcb_connect) connect = nullptr;
  decltype(&xcb_disconnect) disconnect = nullptr;
  decltype(&xcb_connection_has_error) connectionHasError = nullptr;
  decltype(&xcb_get_file_descriptor) getFileDescriptor = nullptr;
  decltype(&xcb_get_setup) getSetup = nullptr;
  decltype(&xcb_setup_roots_iterator) setupRootsIterator = nullptr;
  decltype(&xcb_get_maximum_request_length) getMaximumRequestLength = nullptr;
  decltype(&xcb_generate_id) generateId = nullptr;
  decltype(&xcb_create_window) createWindow = nullptr;
  decltype(&xcb_destroy_window) destroyWindow = nullptr;
  decltype(&xcb_intern_atom) internAtom = nullptr;
  decltype(&xcb_intern_atom_reply) internAtomReply = nullptr;
  decltype(&xcb_get_selection_owner) getSelectionOwner = nullptr;
  decltype(&xcb_get_selection_owner_reply) getSelectionOwnerReply = nullptr;
  decltype(&xcb_set_selection_owner) setSelectionOwner = nullptr;
  decltype(&xcb_convert_selection) convertSelection = nullptr;
  decltype(&xcb_get_property) getProperty = nullptr;
  decltype(&xcb_get_property_reply) getPropertyReply = nullptr;
  decltype(&xcb_get_property_value) getPropertyValue = nullptr;
  decltype(&xcb_get_property_value_length) getPropertyValueLength = nullptr;
  decltype(&xcb_change_property) changeProperty = nullptr;
  decltype(&xcb_delete_property) deleteProperty = nullptr;
  decltype(&xcb_send_event) sendEvent = nullptr;
  decltype(&xcb_flush) flush = nullptr;
  decltype(&xcb_poll_for_event) pollForEvent = nullptr;
};

std::optional<Xcb> loadXcb() {
  void* const library = dlopen("libxcb.so.1", RTLD_LAZY | RTLD_LOCAL);
  if (library == nullptr) return std::nullopt;
  Xcb x;
  const bool complete =
    resolve(library, "xcb_connect", x.connect) && resolve(library, "xcb_disconnect", x.disconnect) &&
    resolve(library, "xcb_connection_has_error", x.connectionHasError) &&
    resolve(library, "xcb_get_file_descriptor", x.getFileDescriptor) &&
    resolve(library, "xcb_get_setup", x.getSetup) &&
    resolve(library, "xcb_setup_roots_iterator", x.setupRootsIterator) &&
    resolve(library, "xcb_get_maximum_request_length", x.getMaximumRequestLength) &&
    resolve(library, "xcb_generate_id", x.generateId) && resolve(library, "xcb_create_window", x.createWindow) &&
    resolve(library, "xcb_destroy_window", x.destroyWindow) && resolve(library, "xcb_intern_atom", x.internAtom) &&
    resolve(library, "xcb_intern_atom_reply", x.internAtomReply) &&
    resolve(library, "xcb_get_selection_owner", x.getSelectionOwner) &&
    resolve(library, "xcb_get_selection_owner_reply", x.getSelectionOwnerReply) &&
    resolve(library, "xcb_set_selection_owner", x.setSelectionOwner) &&
    resolve(library, "xcb_convert_selection", x.convertSelection) &&
    resolve(library, "xcb_get_property", x.getProperty) &&
    resolve(library, "xcb_get_property_reply", x.getPropertyReply) &&
    resolve(library, "xcb_get_property_value", x.getPropertyValue) &&
    resolve(library, "xcb_get_property_value_length", x.getPropertyValueLength) &&
    resolve(library, "xcb_change_property", x.changeProperty) &&
    resolve(library, "xcb_delete_property", x.deleteProperty) && resolve(library, "xcb_send_event", x.sendEvent) &&
    resolve(library, "xcb_flush", x.flush) && resolve(library, "xcb_poll_for_event", x.pollForEvent);
  return complete ? std::optional(x) : std::nullopt;
}

struct FreedByMalloc {
  void operator()(void* memory) const { std::free(memory); }
};
template <typename T>
using Reply = std::unique_ptr<T, FreedByMalloc>;

constexpr std::uint8_t kEventTypeMask = 0x7F;
constexpr std::uint8_t kBytes = 8;
constexpr std::uint8_t kWords = 32;
constexpr std::uint32_t kPasteWords = gui_clipboard::kLongestPaste / 4;

std::string utf8FromLatin1(std::string_view text) {
  std::string out;
  for (const char each : text) {
    const auto byte = static_cast<unsigned char>(each);
    if (byte < 0x80) {
      out += each;
    } else {
      out += static_cast<char>(0xC0 | (byte >> 6));
      out += static_cast<char>(0x80 | (byte & 0x3F));
    }
  }
  return out;
}

class X11Clipboard final : public ClipboardConnection {
 public:
  ~X11Clipboard() override {
    if (connection_ != nullptr) x_.disconnect(connection_);
  }

  std::expected<void, std::string> open() override {
    const std::optional<Xcb> loaded = loadXcb();
    if (!loaded) return std::unexpected(std::string("libxcb.so.1 is missing or incomplete"));
    x_ = *loaded;
    connection_ = x_.connect(nullptr, nullptr);
    if (x_.connectionHasError(connection_) != 0) {
      return std::unexpected(std::string("X server refused connection"));
    }
    root_ = x_.setupRootsIterator(x_.getSetup(connection_)).data->root;
    ownerWindow_ = newWindow();
    askingWindow_ = newWindow();
    clipboard_ = atom("CLIPBOARD");
    manager_ = atom("CLIPBOARD_MANAGER");
    saveTargets_ = atom("SAVE_TARGETS");
    targets_ = atom("TARGETS");
    multiple_ = atom("MULTIPLE");
    atomPair_ = atom("ATOM_PAIR");
    incr_ = atom("INCR");
    property_ = atom("BITOSCOPE_CLIPBOARD");
    utf8_ = atom("UTF8_STRING");
    textTypes_ = {utf8_, atom("text/plain;charset=utf-8"), XCB_ATOM_STRING};
    return {};
  }

  void read(Answer answer) override {
    if (offered_) return answer(*offered_);
    const xcb_window_t owner = ownerOf(clipboard_);
    if (owner == XCB_NONE) return answer(std::nullopt);
    if (question_) {
      if (question_->owner == owner) {
        question_->answer = std::move(answer);
        return;
      }
      [[maybe_unused]] const xcb_window_t keptForLateAnswer = std::exchange(askingWindow_, newWindow());
    }
    question_ = Question{.answer = std::move(answer), .owner = owner, .type = utf8_, .pieces = std::nullopt};
    ask();
  }

  void write(std::string text) override {
    x_.setSelectionOwner(connection_, ownerWindow_, clipboard_, XCB_CURRENT_TIME);
    offered_ = ownerOf(clipboard_) == ownerWindow_ ? std::optional(std::move(text)) : std::nullopt;
  }

  void beforeWait(std::vector<pollfd>& waitFor) override {
    do {
      x_.flush(connection_);
    } while (handleEvents());
    waitFor.push_back({.fd = x_.getFileDescriptor(connection_), .events = POLLIN, .revents = 0});
  }

  std::expected<void, std::string> afterWait([[maybe_unused]] std::span<const pollfd> waited) override {
    handleEvents();
    if (x_.connectionHasError(connection_) != 0) return std::unexpected(std::string("X server is gone"));
    return {};
  }

  void startHandOver() override {
    handedOver_ = !offered_ || ownerOf(manager_) == XCB_NONE;
    if (!handedOver_) {
      x_.convertSelection(connection_, ownerWindow_, manager_, saveTargets_, XCB_ATOM_NONE, XCB_CURRENT_TIME);
    }
  }

  bool handedOver() override { return handedOver_; }

 private:
  struct Question {
    Answer answer;
    xcb_window_t owner = XCB_NONE;
    xcb_atom_t type = XCB_ATOM_NONE;
    std::optional<std::string> pieces;
  };

  xcb_atom_t atom(std::string_view name) {
    const auto asked = x_.internAtom(connection_, 0, static_cast<std::uint16_t>(name.size()), name.data());
    const Reply<xcb_intern_atom_reply_t> reply(x_.internAtomReply(connection_, asked, nullptr));
    return reply ? reply->atom : xcb_atom_t{XCB_ATOM_NONE};
  }

  xcb_window_t newWindow() {
    const xcb_window_t window = x_.generateId(connection_);
    const std::uint32_t events = XCB_EVENT_MASK_PROPERTY_CHANGE;
    x_.createWindow(connection_, 0, window, root_, 0, 0, 1, 1, 0, XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT,
                    XCB_CW_EVENT_MASK, &events);
    return window;
  }

  xcb_window_t ownerOf(xcb_atom_t selection) {
    const auto asked = x_.getSelectionOwner(connection_, selection);
    const Reply<xcb_get_selection_owner_reply_t> reply(x_.getSelectionOwnerReply(connection_, asked, nullptr));
    return reply ? reply->owner : XCB_NONE;
  }

  void ask() {
    x_.deleteProperty(connection_, askingWindow_, property_);
    x_.convertSelection(connection_, askingWindow_, clipboard_, question_->type, property_, XCB_CURRENT_TIME);
  }

  void finish(std::optional<std::string> text) {
    const Question done = std::move(*question_);
    question_.reset();
    if (text && done.type == XCB_ATOM_STRING) text = utf8FromLatin1(*text);
    done.answer(std::move(text));
  }

  Reply<xcb_get_property_reply_t> takeProperty(xcb_window_t window, xcb_atom_t property, std::uint32_t words) {
    constexpr std::uint8_t deleteIt = 1;
    const auto asked = x_.getProperty(connection_, deleteIt, window, property, XCB_GET_PROPERTY_TYPE_ANY, 0, words);
    return Reply<xcb_get_property_reply_t>(x_.getPropertyReply(connection_, asked, nullptr));
  }

  std::string_view bytesOf(const xcb_get_property_reply_t& reply) {
    return {static_cast<const char*>(x_.getPropertyValue(&reply)),
            static_cast<std::size_t>(x_.getPropertyValueLength(&reply))};
  }

  void textArrived(const xcb_selection_notify_event_t& event) {
    if (!question_ || event.requestor != askingWindow_ || event.target != question_->type) return;
    if (event.property == XCB_ATOM_NONE) {
      if (question_->type == XCB_ATOM_STRING) return finish(std::nullopt);
      question_->type = XCB_ATOM_STRING;
      return ask();
    }
    const auto reply = takeProperty(askingWindow_, property_, kPasteWords);
    if (!reply) return finish(std::nullopt);
    if (reply->type == incr_) {
      question_->pieces.emplace();
      return;
    }
    x_.deleteProperty(connection_, askingWindow_, property_);
    finish(std::string(bytesOf(*reply)));
  }

  void pieceArrived(const xcb_property_notify_event_t& event) {
    if (!question_ || !question_->pieces || event.window != askingWindow_ || event.atom != property_ ||
        event.state != XCB_PROPERTY_NEW_VALUE) {
      return;
    }
    const auto reply = takeProperty(askingWindow_, property_, kPasteWords);
    if (!reply) return finish(std::nullopt);
    const std::string_view piece = bytesOf(*reply);
    std::string& pieces = *question_->pieces;
    pieces += piece;
    if (piece.empty()) return finish(std::move(pieces));
    if (reply->bytes_after == 0 && pieces.size() < gui_clipboard::kLongestPaste) return;
    pieces.resize((std::min)(pieces.size(), gui_clipboard::kLongestPaste));
    x_.destroyWindow(connection_, askingWindow_);
    askingWindow_ = newWindow();
    finish(std::move(pieces));
  }

  void setProperty(xcb_window_t window, xcb_atom_t property, xcb_atom_t type, std::uint8_t format, const void* data,
                   std::size_t count) {
    x_.changeProperty(connection_, XCB_PROP_MODE_REPLACE, window, property, type, format,
                      static_cast<std::uint32_t>(count), data);
  }

  bool give(xcb_window_t window, xcb_atom_t type, xcb_atom_t property) {
    if (!offered_ || property == XCB_ATOM_NONE) return false;
    if (type == targets_) {
      const std::array known{targets_, multiple_, textTypes_[0], textTypes_[1], textTypes_[2]};
      setProperty(window, property, XCB_ATOM_ATOM, kWords, known.data(), known.size());
      return true;
    }
    if (type == multiple_) return giveSeveral(window, property);
    const std::size_t longest =
      std::size_t{4} * x_.getMaximumRequestLength(connection_) - sizeof(xcb_change_property_request_t);
    if (!std::ranges::contains(textTypes_, type) || offered_->size() >= longest) return false;
    setProperty(window, property, type, kBytes, offered_->data(), offered_->size());
    return true;
  }

  bool giveSeveral(xcb_window_t window, xcb_atom_t property) {
    constexpr std::uint8_t keepIt = 0;
    constexpr std::uint32_t mostWords = 1024;
    const auto asked = x_.getProperty(connection_, keepIt, window, property, atomPair_, 0, mostWords);
    const Reply<xcb_get_property_reply_t> reply(x_.getPropertyReply(connection_, asked, nullptr));
    if (!reply || reply->format != kWords) return false;
    const std::string_view bytes = bytesOf(*reply);
    std::vector<xcb_atom_t> pairs(bytes.size() / sizeof(xcb_atom_t));
    std::ranges::copy_n(static_cast<const xcb_atom_t*>(x_.getPropertyValue(reply.get())),
                        static_cast<std::ptrdiff_t>(pairs.size()), pairs.begin());
    for (std::size_t i = 0; i + 1 < pairs.size(); i += 2) {
      if (pairs[i] == multiple_ || !give(window, pairs[i], pairs[i + 1])) pairs[i + 1] = XCB_ATOM_NONE;
    }
    setProperty(window, property, atomPair_, kWords, pairs.data(), pairs.size());
    return true;
  }

  void textAsked(const xcb_selection_request_event_t& request) {
    const xcb_atom_t property = request.property != XCB_ATOM_NONE ? request.property : request.target;
    const bool given = request.selection == clipboard_ && give(request.requestor, request.target, property);
    xcb_selection_notify_event_t reply{};
    reply.response_type = XCB_SELECTION_NOTIFY;
    reply.time = request.time;
    reply.requestor = request.requestor;
    reply.selection = request.selection;
    reply.target = request.target;
    reply.property = given ? property : static_cast<xcb_atom_t>(XCB_ATOM_NONE);
    static_assert(sizeof(reply) <= 32);
    std::array<char, 32> event{};
    std::ranges::copy_n(reinterpret_cast<const char*>(&reply), sizeof(reply), event.begin());
    x_.sendEvent(connection_, 0, request.requestor, XCB_EVENT_MASK_NO_EVENT, event.data());
  }

  bool handleEvents() {
    bool any = false;
    while (const Reply<xcb_generic_event_t> event{x_.pollForEvent(connection_)}) {
      any = true;
      switch (event->response_type & kEventTypeMask) {
      case XCB_SELECTION_NOTIFY: {
        const auto& notify = reinterpret_cast<const xcb_selection_notify_event_t&>(*event);
        if (notify.selection == manager_) {
          handedOver_ = true;
        } else {
          textArrived(notify);
        }
        break;
      }
      case XCB_PROPERTY_NOTIFY:
        pieceArrived(reinterpret_cast<const xcb_property_notify_event_t&>(*event));
        break;
      case XCB_SELECTION_REQUEST:
        textAsked(reinterpret_cast<const xcb_selection_request_event_t&>(*event));
        break;
      case XCB_SELECTION_CLEAR:
        if (ownerOf(clipboard_) != ownerWindow_) offered_.reset();
        break;
      default:
        break;
      }
    }
    return any;
  }

  Xcb x_;
  xcb_connection_t* connection_ = nullptr;
  xcb_window_t root_ = XCB_NONE;
  xcb_window_t ownerWindow_ = XCB_NONE;
  xcb_window_t askingWindow_ = XCB_NONE;
  xcb_atom_t clipboard_ = XCB_ATOM_NONE;
  xcb_atom_t manager_ = XCB_ATOM_NONE;
  xcb_atom_t saveTargets_ = XCB_ATOM_NONE;
  xcb_atom_t targets_ = XCB_ATOM_NONE;
  xcb_atom_t multiple_ = XCB_ATOM_NONE;
  xcb_atom_t atomPair_ = XCB_ATOM_NONE;
  xcb_atom_t incr_ = XCB_ATOM_NONE;
  xcb_atom_t property_ = XCB_ATOM_NONE;
  xcb_atom_t utf8_ = XCB_ATOM_NONE;
  std::array<xcb_atom_t, 3> textTypes_{};
  std::optional<Question> question_;
  std::optional<std::string> offered_;
  bool handedOver_ = false;
};

}

std::unique_ptr<ClipboardConnection> makeX11Clipboard() { return std::make_unique<X11Clipboard>(); }

}
