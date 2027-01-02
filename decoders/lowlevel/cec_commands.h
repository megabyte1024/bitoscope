/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

enum class CecClass : uint32_t {
  bit,
  start,
  header,
  opcode,
  operand,
  eom,
  ack,
  noAck,
  refused,
  notRefused,
  physicalAddress,
  originalAddress,
  newAddress,
  vendorId,
  deviceType,
  key,
  powerStatus,
  cecVersion,
  audioStatus,
  featureOpcode,
  abortReason,
  audioMode,
  deckInfo,
  playMode,
  deckControlMode,
  statusRequest,
  menuRequest,
  menuState,
  displayControl,
  audioRate,
  pollingMessage,
  unknownMessage,
  notAcknowledged,
  refusedBroadcast,
  wrongBitTime,
  errorNotification,
  messageCut,
  messageTooLong,
};

constexpr uint32_t kCecOpcodeClasses = 0x100;

struct CecValue {
  uint32_t cls = 0;
  uint32_t value = 0;
};

struct CecMessage {
  uint32_t cls = 0;
  std::string text{};
};

std::vector<plugin::AnnotationClass> cecClasses();
std::string cecHeaderText(uint8_t header);
CecValue cecOperandValue(std::span<const uint8_t> message);
CecMessage cecMessage(std::span<const uint8_t> message);

}
