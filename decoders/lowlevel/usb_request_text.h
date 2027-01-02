/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>

namespace bitoscope::decoders_lowlevel {

using UsbSetup = std::array<uint8_t, 8>;

bool usbReadsToHost(const UsbSetup& setup);
uint16_t usbLengthOf(const UsbSetup& setup);
bool usbHasDescriptors(const UsbSetup& setup);
std::string usbRequestText(const UsbSetup& setup);
std::string usbDescriptorText(std::span<const uint8_t> bytes, uint8_t index);

}
