/*
 * SPDX-License-Identifier: MIT
 */

#include "lowlevel_decoders.h"

#include <algorithm>
#include <array>
#include <format>

#include "native_can.h"
#include "native_cec.h"
#include "native_cjtag.h"
#include "native_dali.h"
#include "native_dshot.h"
#include "native_espi.h"
#include "native_flexray.h"
#include "native_i2c.h"
#include "native_i2s.h"
#include "native_i3c.h"
#include "native_infrared.h"
#include "native_jtag.h"
#include "native_lpc.h"
#include "native_manchester.h"
#include "native_mdio.h"
#include "native_onewire.h"
#include "native_parallel.h"
#include "native_ps2.h"
#include "native_psi5.h"
#include "native_pwm.h"
#include "native_quadrature.h"
#include "native_rffe.h"
#include "native_sd_bus.h"
#include "native_sent.h"
#include "native_spi.h"
#include "native_spmi.h"
#include "native_swd.h"
#include "native_swim.h"
#include "native_swo.h"
#include "native_tpiu.h"
#include "native_uart.h"
#include "native_usb.h"
#include "native_wiegand.h"
#include "native_ws2812.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr std::string_view kPluginVersion = "0.6.0";

template <typename Decoder>
std::unique_ptr<plugin::ProtocolDecoder> make() {
  return std::make_unique<Decoder>();
}

struct Offered {
  std::string_view name;
  std::unique_ptr<plugin::ProtocolDecoder> (*make)();
};

constexpr auto kOffered = std::to_array<Offered>({
    {"uart", make<NativeUart>},
    {"spi", make<NativeSpi>},
    {"i2c", make<NativeI2c>},
    {"i3c", make<NativeI3c>},
    {"rffe", make<NativeRffe>},
    {"spmi", make<NativeSpmi>},
    {"lpc", make<NativeLpc>},
    {"espi", make<NativeEspi>},
    {"can", make<NativeCan>},
    {"tpiu", make<NativeTpiu>},
    {"i2s", make<NativeI2s>},
    {"onewire", make<NativeOneWire>},
    {"jtag", make<NativeJtag>},
    {"swd", make<NativeSwd>},
    {"swo", make<NativeSwo>},
    {"mdio", make<NativeMdio>},
    {"ps2", make<NativePs2>},
    {"parallel", make<NativeParallel>},
    {"sent", make<NativeSent>},
    {"infrared", make<NativeInfrared>},
    {"manchester", make<NativeManchester>},
    {"sd_bus", make<NativeSdBus>},
    {"usb", make<NativeUsb>},
    {"psi5", make<NativePsi5>},
    {"flexray", make<NativeFlexray>},
    {"cjtag", make<NativeCjtag>},
    {"swim", make<NativeSwim>},
    {"dali", make<NativeDali>},
    {"cec", make<NativeCec>},
    {"wiegand", make<NativeWiegand>},
    {"ws2812", make<NativeWs2812>},
    {"dshot", make<NativeDshot>},
    {"pwm", make<NativePwm>},
    {"quadrature", make<NativeQuadrature>},
});

}

std::unique_ptr<plugin::ProtocolDecoder> makeLowLevelDecoder(std::string_view name) {
  const auto offered = std::ranges::find(kOffered, name, &Offered::name);
  return offered == kOffered.end() ? nullptr : offered->make();
}

std::expected<void, std::string> addLowLevelDecoders(plugin::Decoders& decoders) {
  decoders.setPluginVersion(kPluginVersion);
  decoders.setRunsScripts(false);
  for (const Offered& offered : kOffered) {
    if (!decoders.add(offered.make())) {
      return std::unexpected(std::format("SDK refused decoder '{}'", offered.name));
    }
  }
  return {};
}

}
