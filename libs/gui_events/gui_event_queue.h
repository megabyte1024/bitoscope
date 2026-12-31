/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <string_view>
#include <type_traits>
#include <typeindex>
#include <typeinfo>
#include <utility>
#include <vector>

namespace bitoscope::gui_events {

class Listeners {
 public:
  template <typename... Events>
  explicit Listeners(const Events&... listeners)
      : known_{Known{std::type_index(typeid(Events)), &listeners}...} {}

  template <typename Events, typename News>
  void tell(const News& news) const {
    for (const Known& known : known_) {
      if (known.kind == std::type_index(typeid(Events))) news(*static_cast<const Events*>(known.listener));
    }
  }

 private:
  struct Known {
    std::type_index kind;
    const void* listener = nullptr;
  };

  std::vector<Known> known_;
};

class GuiEventQueue {
 public:
  void post(std::function<void()> work);
  void wakeWithNothingToTell();

  template <typename Events, typename News>
    requires std::is_invocable_v<const News&, const Events&>
  void tell(News news) {
    add([news = std::move(news)](const Listeners& listeners) { listeners.tell<Events>(news); });
  }

  template <typename Events, typename... Heard, typename... Facts>
  void tell(std::function<void(Heard...)> Events::*event, Facts... facts) {
    static_assert((!std::is_same_v<Facts, std::string_view> && ...),
                  "text is heard later, on another thread: tell it as std::string");
    tell<Events>([event, ... facts = std::move(facts)](const Events& listener) {
      if (const auto& hears = listener.*event) hears(facts...);
    });
  }

  template <typename... Events>
  std::size_t drain(const Events&... listeners) {
    return drainInto(Listeners(listeners...));
  }

  void waitForEvent(std::chrono::milliseconds limit);

  void setWakeCallback(std::function<void()> wake);

  std::size_t pendingCountForTest() const;

 private:
  using Event = std::function<void(const Listeners& listeners)>;

  void add(Event event);
  std::size_t drainInto(const Listeners& listeners);

  mutable std::mutex mutex_;
  std::condition_variable posted_;
  std::deque<Event> queue_;
  std::function<void()> wake_;
};

}
