/*
 * SPDX-License-Identifier: MIT
 */

#include "device_texts.h"

#include "tr.h"

namespace bitoscope::gui {

std::string driverVersionLine(std::string_view driver, std::string_view version) {
  return version.empty() ? trf("Driver {}, no version given", driver) : trf("Driver {}, version {}", driver, version);
}

std::string reasonText(gui_devices::ReasonWords words) {
  switch (words) {
  case gui_devices::ReasonWords::None:
    break;
  case gui_devices::ReasonWords::Busy:
    return tr("in use by another program");
  case gui_devices::ReasonWords::NoPermission:
    return tr("no permission");
  case gui_devices::ReasonWords::FirmwareLoading:
    return tr("firmware loading");
  case gui_devices::ReasonWords::DriverEnded:
    return tr("driver is started again");
  case gui_devices::ReasonWords::Other:
    return tr("not available");
  case gui_devices::ReasonWords::NoAnswerYet:
    return tr("no answer yet");
  case gui_devices::ReasonWords::WaitingForDevice:
    return tr("waiting for device to come back");
  }
  return {};
}

std::string reasonWithDetail(gui_devices::ReasonWords words, const std::string& detail) {
  const std::string text = reasonText(words);
  if (text.empty() || detail.empty()) {
    return text.empty() ? detail : text;
  }
  return trf("{}: {}", text, detail);
}

}
