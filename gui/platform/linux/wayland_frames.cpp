/*
 * SPDX-License-Identifier: MIT
 */

#include "wayland_frames.h"

#include "dynamic_library.h"

#include <wayland-client.h>

#include <cstdint>
#include <string_view>

namespace bitoscope::gui::linux_platform {

bool compositorDrawsWindowFrames() {
  void* const library = dlopen("libwayland-client.so.0", RTLD_LAZY | RTLD_LOCAL);
  if (library == nullptr) return false;
  decltype(&wl_display_connect) connect = nullptr;
  decltype(&wl_display_disconnect) disconnect = nullptr;
  decltype(&wl_display_roundtrip) roundtrip = nullptr;
  decltype(&wl_proxy_marshal_flags) request = nullptr;
  decltype(&wl_proxy_add_listener) addListener = nullptr;
  decltype(&wl_proxy_destroy) destroy = nullptr;
  const wl_interface* registryInterface = nullptr;
  if (!resolve(library, "wl_display_connect", connect) || !resolve(library, "wl_display_disconnect", disconnect) ||
      !resolve(library, "wl_display_roundtrip", roundtrip) || !resolve(library, "wl_proxy_marshal_flags", request) ||
      !resolve(library, "wl_proxy_add_listener", addListener) || !resolve(library, "wl_proxy_destroy", destroy) ||
      !resolve(library, "wl_registry_interface", registryInterface)) {
    return false;
  }
  wl_display* const display = connect(nullptr);
  if (display == nullptr) return false;

  bool offered = false;
  wl_registry_listener listener{};
  listener.global = [](void* found, wl_registry*, std::uint32_t, const char* interface, std::uint32_t) {
    if (std::string_view(interface) == "zxdg_decoration_manager_v1") *static_cast<bool*>(found) = true;
  };
  listener.global_remove = [](void*, wl_registry*, std::uint32_t) {};
  constexpr std::uint32_t version = 1;
  wl_proxy* const registry = request(reinterpret_cast<wl_proxy*>(display), WL_DISPLAY_GET_REGISTRY, registryInterface,
                                     version, 0, nullptr);
  if (registry != nullptr) {
    using Handler = void (*)();
    addListener(registry, reinterpret_cast<Handler*>(&listener), &offered);
    roundtrip(display);
    destroy(registry);
  }
  disconnect(display);
  return offered;
}

}
