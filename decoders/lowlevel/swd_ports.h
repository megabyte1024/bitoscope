/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>

#include "swd_request.h"

namespace bitoscope::decoders_lowlevel {

class SwdPorts {
 public:
  void connectionBegins() { *this = SwdPorts(); }
  void lineReset();
  void transfersMissed();

  uint32_t turnaround() const { return turnaround_; }
  std::optional<bool> overrunDetection() const { return selected_.overrunDetection; }
  void overrunDetectionIs(bool on) { selected_.overrunDetection = on; }

  std::string registerName(const SwdRequest& request, bool inResetState) const;
  std::string originOfReadValue(const SwdRequest& request) const;

  void targetSelected(uint32_t target);
  void transferDone(const SwdRequest& request, uint32_t value, bool parityFits, bool inResetState);
  void transferFaulted() { selected_.postedRead.reset(); }

 private:
  enum class DpRegister {
    unknown, dpidr, dpidr1, baseptr0, baseptr1, abort, ctrlStat, dlcr, targetid, dlpidr, eventstat, select1,
    resend, select, rdbuff
  };

  struct ApRegister {
    uint64_t port = 0;
    uint32_t offset = 0;
    bool adiv6 = false;

    bool isIdr() const { return offset == (adiv6 ? 0xDFC : 0xFC); }
  };

  struct PostedRead {
    std::string registerName;
    std::optional<uint64_t> portWhoseIdrItIs;
  };

  struct DebugPort {
    std::optional<uint32_t> version{};
    std::optional<uint32_t> bank{};
    std::optional<uint32_t> select{};
    uint32_t select1 = 0;
    std::optional<bool> overrunDetection{};
    std::optional<PostedRead> postedRead{};
    std::optional<PostedRead> lastValueSent{};
    std::set<uint64_t> otherThanMemoryPorts{};

    void lineReset();
    bool adiv6() const { return version == kVersionOfAdiv6; }
  };

  static constexpr uint32_t kVersionOfAdiv6 = 3;

  static std::string_view nameOf(DpRegister dpRegister);
  DpRegister dpRegister(const SwdRequest& request, bool inResetState) const;
  std::optional<ApRegister> apRegister(uint32_t address) const;
  std::string nameOf(const ApRegister& apRegister) const;
  void apValueSent(uint32_t value, bool parityFits);

  DebugPort selected_{};
  std::optional<uint32_t> target_{};
  std::map<uint32_t, DebugPort> otherTargets_{};
  uint32_t turnaround_ = 1;
};

}
