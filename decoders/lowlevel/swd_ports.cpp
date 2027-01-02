/*
 * SPDX-License-Identifier: MIT
 */

#include "swd_ports.h"

#include <array>
#include <format>
#include <string_view>
#include <utility>

namespace bitoscope::decoders_lowlevel {

namespace {

std::string_view memoryPortRegister(uint32_t offset) {
  switch (offset) {
    case 0x00: return "CSW";
    case 0x04: return "TAR";
    case 0x08: return "TAR high";
    case 0x0C: return "DRW";
    case 0x10: return "BD0";
    case 0x14: return "BD1";
    case 0x18: return "BD2";
    case 0x1C: return "BD3";
    case 0x20: return "MBT";
    case 0x30: return "T0TR";
    case 0xE0: return "CFG1";
    case 0xF0: return "BASE high";
    case 0xF4: return "CFG";
    case 0xF8: return "BASE";
    case 0xFC: return "IDR";
    default: return {};
  }
}

}

void SwdPorts::DebugPort::lineReset() {
  postedRead.reset();
  lastValueSent.reset();
  if (adiv6()) bank = 0;
}

void SwdPorts::lineReset() {
  turnaround_ = 1;
  if (target_) {
    otherTargets_[*target_] = std::exchange(selected_, {});
    target_.reset();
  }
  selected_.lineReset();
}

void SwdPorts::transfersMissed() {
  otherTargets_.clear();
  selected_ = {.version = selected_.version, .otherThanMemoryPorts = std::move(selected_.otherThanMemoryPorts)};
}

void SwdPorts::targetSelected(uint32_t target) {
  const auto known = otherTargets_.find(target);
  selected_ = known == otherTargets_.end() ? DebugPort{} : known->second;
  selected_.lineReset();
  target_ = target;
}

std::string_view SwdPorts::nameOf(DpRegister dpRegister) {
  switch (dpRegister) {
    case DpRegister::unknown: break;
    case DpRegister::dpidr: return "DPIDR";
    case DpRegister::dpidr1: return "DPIDR1";
    case DpRegister::baseptr0: return "BASEPTR0";
    case DpRegister::baseptr1: return "BASEPTR1";
    case DpRegister::abort: return "ABORT";
    case DpRegister::ctrlStat: return "CTRL/STAT";
    case DpRegister::dlcr: return "DLCR";
    case DpRegister::targetid: return "TARGETID";
    case DpRegister::dlpidr: return "DLPIDR";
    case DpRegister::eventstat: return "EVENTSTAT";
    case DpRegister::select1: return "SELECT1";
    case DpRegister::resend: return "RESEND";
    case DpRegister::select: return "SELECT";
    case DpRegister::rdbuff: return "RDBUFF";
  }
  return {};
}

SwdPorts::DpRegister SwdPorts::dpRegister(const SwdRequest& request, bool inResetState) const {
  const std::optional<uint32_t>& bank = selected_.bank;
  switch (request.address) {
    case 0x0: {
      if (!request.read) return DpRegister::abort;
      const bool notBanked = selected_.version && !selected_.adiv6();
      if (inResetState || notBanked || bank == 0) return DpRegister::dpidr;
      constexpr std::array kBanked{DpRegister::dpidr, DpRegister::dpidr1, DpRegister::baseptr0, DpRegister::baseptr1};
      return selected_.adiv6() && bank && *bank < kBanked.size() ? kBanked[*bank] : DpRegister::unknown;
    }
    case 0x4: {
      constexpr std::array kBanked{DpRegister::ctrlStat, DpRegister::dlcr,      DpRegister::targetid,
                                   DpRegister::dlpidr,   DpRegister::eventstat, DpRegister::select1};
      const size_t banks = selected_.adiv6() ? kBanked.size() : kBanked.size() - 1;
      return bank && *bank < banks ? kBanked[*bank] : DpRegister::unknown;
    }
    case 0x8: return request.read ? DpRegister::resend : DpRegister::select;
    default: return request.read ? DpRegister::rdbuff : DpRegister::unknown;
  }
}

std::optional<SwdPorts::ApRegister> SwdPorts::apRegister(uint32_t address) const {
  if (!selected_.select) return std::nullopt;
  const uint32_t select = *selected_.select;
  constexpr uint32_t kZeroInAdiv5 = 0x00FF'FF00;
  const bool adiv6 = selected_.version ? selected_.adiv6() : (select & kZeroInAdiv5) != 0;
  if (!adiv6) return ApRegister{.port = select >> 24, .offset = (select & 0xF0) | address};
  return ApRegister{.port = uint64_t{selected_.select1} << 32 | (select & 0xFFFF'F000),
                    .offset = (select & 0xFF0) | address,
                    .adiv6 = true};
}

std::string SwdPorts::nameOf(const ApRegister& ap) const {
  constexpr uint32_t kFirstRegisterInAdiv6 = 0xD00;
  const bool inMemoryPort = ap.isIdr() || !selected_.otherThanMemoryPorts.contains(ap.port);
  std::string_view name;
  if (inMemoryPort) {
    if (!ap.adiv6) name = memoryPortRegister(ap.offset);
    if (ap.adiv6 && ap.offset >= kFirstRegisterInAdiv6) name = memoryPortRegister(ap.offset - kFirstRegisterInAdiv6);
  }
  const std::string port = ap.adiv6 ? std::format("AP 0x{:04X}", ap.port) : std::format("AP {}", ap.port);
  if (!name.empty()) return std::format("{} {}", port, name);
  return std::format("{} register 0x{:0{}X}", port, ap.offset, ap.adiv6 ? 3 : 2);
}

std::string SwdPorts::registerName(const SwdRequest& request, bool inResetState) const {
  if (request.ap) {
    const auto ap = apRegister(request.address);
    return ap ? nameOf(*ap) : std::format("AP register 0x{:02X}", request.address);
  }
  const std::string_view name = nameOf(dpRegister(request, inResetState));
  return !name.empty() ? std::format("DP {}", name) : std::format("DP register 0x{:02X}", request.address);
}

std::string SwdPorts::originOfReadValue(const SwdRequest& request) const {
  if (!request.read) return {};
  const DpRegister dp = request.ap ? DpRegister::unknown : dpRegister(request, false);
  const bool postedValue = request.ap || dp == DpRegister::rdbuff;
  if (postedValue && selected_.postedRead) return selected_.postedRead->registerName;
  if (dp == DpRegister::resend && selected_.lastValueSent) return selected_.lastValueSent->registerName;
  return request.ap ? "earlier read" : std::string();
}

void SwdPorts::apValueSent(uint32_t value, bool parityFits) {
  constexpr uint32_t kMemoryPortClass = 8;
  selected_.lastValueSent = std::exchange(selected_.postedRead, std::nullopt);
  const auto& sent = selected_.lastValueSent;
  if (!parityFits || !sent || !sent->portWhoseIdrItIs) return;
  if (((value >> 13) & 0xF) != kMemoryPortClass) selected_.otherThanMemoryPorts.insert(*sent->portWhoseIdrItIs);
}

void SwdPorts::transferDone(const SwdRequest& request, uint32_t value, bool parityFits, bool inResetState) {
  if (!target_) otherTargets_.clear();
  if (request.ap) {
    if (request.read) {
      apValueSent(value, parityFits);
      const auto ap = apRegister(request.address);
      selected_.postedRead = {.registerName = registerName(request, inResetState),
                              .portWhoseIdrItIs = ap && ap->isIdr() ? std::optional(ap->port) : std::nullopt};
    } else {
      selected_.postedRead.reset();
    }
    return;
  }
  const DpRegister dp = dpRegister(request, inResetState);
  if (!request.read) selected_.postedRead.reset();
  if (dp == DpRegister::rdbuff) apValueSent(value, parityFits);
  if (!parityFits) return;
  if (dp == DpRegister::ctrlStat) selected_.overrunDetection = (value & 1) != 0;
  if (dp == DpRegister::dpidr) {
    const uint32_t version = (value >> 12) & 0xF;
    if (version >= 1 && version <= kVersionOfAdiv6) selected_.version = version;
    if (inResetState) selected_.lineReset();
  }
  if (request.read) return;
  if (dp == DpRegister::dlcr) turnaround_ = ((value >> 8) & 3) + 1;
  if (dp == DpRegister::select1) selected_.select1 = value;
  if (dp == DpRegister::select) {
    selected_.select = value;
    selected_.bank = value & 0xF;
  }
}

}
