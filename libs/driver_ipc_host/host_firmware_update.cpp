/*
 * SPDX-License-Identifier: MIT
 */

#include "host_firmware_update.h"

#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include <capnp/message.h>

#include "firmware_update.capnp.h"
#include "ipc_capnp_boundary.h"
#include "ipc_capnp_values.h"

namespace bitoscope::ipc::firmware {

namespace {

namespace w = bitoscope::ipc::wire::firmware;
using detail::asData;
using detail::asText;

template <typename Enum, typename Wire>
std::optional<DecodeError> readEnum(Wire wire, Enum last, std::string_view what, Enum& out) {
  const auto value = static_cast<uint16_t>(wire);
  if (value > static_cast<uint16_t>(last)) {
    return DecodeError{DecodeErrorKind::unknownEnum, std::format("unknown {} {}", what, value), {}, 0};
  }
  out = static_cast<Enum>(value);
  return std::nullopt;
}

std::optional<DecodeError> read(w::FirmwareUpdateEvent::Reader in, FirmwareUpdateEvent& out) {
  switch (in.which()) {
    case w::FirmwareUpdateEvent::NONE:
      return emptyUnion("firmware update event holds nothing");
    case w::FirmwareUpdateEvent::PROGRESS: {
      const auto wire = in.getProgress();
      Progress progress;
      if (auto bad = readEnum(wire.getPhase(), Phase::finishing, "firmware update phase", progress.phase)) return bad;
      progress.imageName = detail::toString(wire.getImageName());
      progress.bytesSent = wire.getBytesSent();
      progress.bytesTotal = wire.getBytesTotal();
      progress.attempt = wire.getAttempt();
      progress.attempts = wire.getAttempts();
      progress.resends = wire.getResends();
      out = std::move(progress);
      return std::nullopt;
    }
    case w::FirmwareUpdateEvent::FINISHED: {
      const auto wire = in.getFinished();
      Finished finished;
      if (auto bad = readEnum(wire.getOutcome(), Outcome::needsReplug, "firmware update outcome", finished.outcome)) {
        return bad;
      }
      finished.message = detail::toString(wire.getMessage());
      finished.canCapture = wire.getCanCapture();
      finished.attempts = wire.getAttempts();
      finished.deviceId = detail::toString(wire.getDeviceId());
      finished.replugBeforeCapture = wire.getReplugBeforeCapture();
      out = std::move(finished);
      return std::nullopt;
    }
  }
  return unknownMember("firmware update event", static_cast<uint16_t>(in.which()));
}

}

std::expected<Bytes, std::string> encodeCommand(const FirmwareUpdateCommand& command) {
  return detail::buildMessage([&](capnp::MessageBuilder& message) {
    auto root = message.initRoot<w::FirmwareUpdateCommand>();
    if (const auto* begin = std::get_if<BeginUpload>(&command)) {
      auto out = root.initBeginUpload();
      out.setTotalBytes(begin->totalBytes);
      if (!begin->fileName.empty()) out.setFileName(asText(begin->fileName));
    } else if (const auto* piece = std::get_if<UploadPiece>(&command)) {
      auto out = root.initUploadPiece();
      out.setUploadId(piece->uploadId);
      out.setOffset(piece->offset);
      if (!piece->bytes.empty()) out.setBytes(asData(piece->bytes));
    } else if (const auto* check = std::get_if<Check>(&command)) {
      auto out = root.initCheck();
      out.setUploadId(check->uploadId);
      if (!check->model.empty()) out.setModel(asText(check->model));
      out.setConfirmUnknownFile(check->confirmUnknownFile);
      out.setConfirmOtherModel(check->confirmOtherModel);
    } else if (const auto* start = std::get_if<Start>(&command)) {
      auto out = root.initStart();
      out.setUploadId(start->uploadId);
      if (!start->model.empty()) out.setModel(asText(start->model));
      out.setConfirmUnknownFile(start->confirmUnknownFile);
      out.setConfirmOtherModel(start->confirmOtherModel);
    } else if (const auto* cancel = std::get_if<Cancel>(&command)) {
      root.initCancel().setConfirmCannotCapture(cancel->confirmCannotCapture);
    } else if (std::holds_alternative<StartProgram>(command)) {
      root.setStartProgram();
    } else {
      root.setStatus();
    }
  });
}

std::expected<FirmwareUpdateInfo, DecodeError> decodeInfo(std::span<const uint8_t> bytes) {
  FirmwareUpdateInfo out;
  auto error = detail::readMessage(bytes, [&](capnp::MessageReader& reader) -> std::optional<DecodeError> {
    auto root = reader.getRoot<w::FirmwareUpdateInfo>();
    if (auto bad = readEnum(root.getRunning(), Running::bootloader, "running program", out.running)) return bad;
    out.model = detail::toString(root.getModel());
    for (capnp::Text::Reader model : root.getModelChoices()) out.modelChoices.push_back(detail::toString(model));
    out.fileDescription = detail::toString(root.getFileDescription());
    out.estimatedSeconds = root.getEstimatedSeconds();
    return std::nullopt;
  });
  if (error) return std::unexpected(std::move(*error));
  return out;
}

std::expected<UploadReply, DecodeError> decodeUploadReply(std::span<const uint8_t> bytes) {
  UploadReply out;
  auto error = detail::readMessage(bytes, [&](capnp::MessageReader& reader) -> std::optional<DecodeError> {
    out.uploadId = reader.getRoot<w::UploadReply>().getUploadId();
    return std::nullopt;
  });
  if (error) return std::unexpected(std::move(*error));
  return out;
}

std::expected<CheckReply, DecodeError> decodeCheckReply(std::span<const uint8_t> bytes) {
  CheckReply out;
  auto error = detail::readMessage(bytes, [&](capnp::MessageReader& reader) -> std::optional<DecodeError> {
    auto root = reader.getRoot<w::CheckReply>();
    if (auto bad = readEnum(root.getVerdict(), Verdict::otherModel, "firmware check verdict", out.verdict)) return bad;
    out.fileModel = detail::toString(root.getFileModel());
    out.sha256 = detail::toBytes(root.getSha256());
    out.message = detail::toString(root.getMessage());
    return std::nullopt;
  });
  if (error) return std::unexpected(std::move(*error));
  return out;
}

std::expected<CancelReply, DecodeError> decodeCancelReply(std::span<const uint8_t> bytes) {
  CancelReply out;
  auto error = detail::readMessage(bytes, [&](capnp::MessageReader& reader) -> std::optional<DecodeError> {
    return readEnum(reader.getRoot<w::CancelReply>().getAnswer(), CancelAnswer::tooLate, "cancel answer", out.answer);
  });
  if (error) return std::unexpected(std::move(*error));
  return out;
}

std::expected<FirmwareUpdateEvent, DecodeError> decodeEvent(std::span<const uint8_t> bytes) {
  FirmwareUpdateEvent out;
  auto error = detail::readMessage(bytes, [&](capnp::MessageReader& reader) -> std::optional<DecodeError> {
    return read(reader.getRoot<w::FirmwareUpdateEvent>(), out);
  });
  if (error) return std::unexpected(std::move(*error));
  return out;
}

std::expected<StatusReply, DecodeError> decodeStatusReply(std::span<const uint8_t> bytes) {
  StatusReply out;
  auto error = detail::readMessage(bytes, [&](capnp::MessageReader& reader) -> std::optional<DecodeError> {
    auto root = reader.getRoot<w::StatusReply>();
    out.running = root.getRunning();
    if (root.hasLast() && root.getLast().which() != w::FirmwareUpdateEvent::NONE) {
      FirmwareUpdateEvent last;
      if (auto bad = read(root.getLast(), last)) return bad;
      out.last = std::move(last);
    }
    return std::nullopt;
  });
  if (error) return std::unexpected(std::move(*error));
  return out;
}

}
