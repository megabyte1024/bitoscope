/*
 * SPDX-License-Identifier: MIT
 */

#include "usb_packet.h"

#include <algorithm>
#include <array>
#include <format>

#include "native_usb.h"
#include "numbers_as_text.h"

namespace bitoscope::decoders_lowlevel {

namespace {

using U = NativeUsb;

constexpr uint64_t kSyncBits = 8;
constexpr uint64_t kPidEnd = 16;
constexpr uint64_t kOnesTooMany = 7;
constexpr uint64_t kMostFullBytes = 1'027;
constexpr uint64_t kMostLowBytes = 64;
constexpr uint64_t kLeastFullRate = 48'000'000'000;

uint32_t usbCrc(std::span<const uint8_t> bytes, uint32_t bitCount, uint32_t reflected, uint32_t mask) {
  uint32_t rest = mask;
  for (uint32_t i = 0; i < bitCount; ++i) {
    const bool out = ((rest ^ (bytes[i / 8] >> i % 8)) & 1u) != 0;
    rest >>= 1;
    if (out) rest ^= reflected;
  }
  return ~rest & mask;
}

bool lengthRight(UsbPid pid, size_t after) {
  if (pid == UsbPid::split) return true;
  if (usbIsToken(pid)) return after == 2;
  if (usbIsData(pid)) return after >= 2;
  return after == 0;
}

}

bool usbIsToken(UsbPid pid) {
  return pid == UsbPid::out || pid == UsbPid::in || pid == UsbPid::setup || pid == UsbPid::sof || pid == UsbPid::ping;
}

bool usbIsData(UsbPid pid) {
  return pid == UsbPid::data0 || pid == UsbPid::data1 || pid == UsbPid::data2 || pid == UsbPid::mdata;
}

std::string_view usbPidName(UsbPid pid) {
  static constexpr std::array<std::string_view, 16> kNames{"Reserved", "OUT",   "ACK",   "DATA0", "PING",  "SOF",
                                                           "NYET",     "DATA2", "SPLIT", "IN",    "NAK",   "DATA1",
                                                           "PRE",      "SETUP", "STALL", "MDATA"};
  return kNames[static_cast<size_t>(pid)];
}

std::string usbByteCount(size_t count) {
  return std::format("{} {}", display_text::withThousands(count), count == 1 ? "byte" : "bytes");
}

std::string usbHexBytes(std::span<const uint8_t> bytes) {
  std::string text = usbByteCount(bytes.size());
  for (const uint8_t byte : bytes) text += std::format(" {:02X}", byte);
  return text;
}

void UsbPacketReader::start(uint64_t at, bool lowBus, bool mayBeLow) {
  open_ = true;
  lowBus_ = lowBus;
  mayBeLow_ = mayBeLow;
  low_ = lowBus;
  rateKnown_ = lowBus;
  stuffed_ = false;
  ones_ = 0;
  begin_ = at;
  runStart_ = at;
  clock_ = 0;
  bits_.clear();
}

int64_t UsbPacketReader::positionOf(uint64_t sample) const {
  constexpr uint64_t kLongerThanAnyPacket = uint64_t{1} << 29;
  return static_cast<int64_t>((std::min)(sample - begin_, kLongerThanAnyPacket) * bitsPerKilosecond());
}

uint64_t UsbPacketReader::bitsUntil(uint64_t sample) const {
  const int64_t bit = static_cast<int64_t>(rate_);
  const int64_t passed = positionOf(sample) - clock_ + bit / 2;
  return passed > 0 ? static_cast<uint64_t>(passed / bit) : 0;
}

std::optional<UsbPacket> UsbPacketReader::transition(uint64_t at) {
  if (!rateKnown_) {
    rateKnown_ = true;
    // WHY: Packet behind PRE runs at low speed with polarity of full speed, so only its first bit time tells.
    low_ = at - begin_ > 4 * rate_ / kUsbFullBitsPerKilosecond;
    if (low_ ? !mayBeLow_ : rate_ < kLeastFullRate) {
      open_ = false;
      return std::nullopt;
    }
  }
  const uint64_t count = (std::max<uint64_t>)(bitsUntil(at), 1);
  if (count > kOnesTooMany) return stuffingError();
  auto ended = takeRun(at, count);
  if (!open_) return ended;
  const int64_t expected = clock_ + static_cast<int64_t>(count * rate_);
  clock_ = expected + (positionOf(at) - expected) / 2;
  runStart_ = at;
  return ended;
}

std::optional<UsbPacket> UsbPacketReader::quietUntil(uint64_t reached) {
  if (!open_ || reached < begin_) return std::nullopt;
  if (!rateKnown_) {
    // WHY: State that lasts longer than any first bit would else hold results of window back until it ends.
    if (reached - begin_ > kOnesTooMany * rate_ / kUsbLowBitsPerKilosecond) open_ = false;
    return std::nullopt;
  }
  if (bitsUntil(reached) <= kOnesTooMany) return std::nullopt;
  return stuffingError();
}

bool UsbPacketReader::take(uint8_t value, UsbSpan at) {
  if (stuffed_) {
    stuffed_ = false;
    return true;
  }
  if (bits_.size() < kSyncBits && value != (bits_.size() == kSyncBits - 1 ? 1 : 0)) return false;
  bits_.push_back({at, value});
  ones_ = value != 0 ? ones_ + 1 : 0;
  stuffed_ = ones_ == kOnesTooMany - 1;
  if (stuffed_) ones_ = 0;
  return true;
}

std::optional<UsbPacket> UsbPacketReader::takeRun(uint64_t to, uint64_t count) {
  const uint64_t length = to - runStart_;
  for (uint64_t i = 0; i < count; ++i) {
    const UsbSpan at{runStart_ + length * i / count, runStart_ + length * (i + 1) / count};
    if (!take(i == 0 ? 0 : 1, {at.begin, (std::max)(at.end, at.begin + 1)})) {
      open_ = false;
      return std::nullopt;
    }
    if (bits_.size() == kPidEnd && !lowBus_ && !low_ && checkedPid() == UsbPid::pre) return finishPreamble();
    if (bits_.size() > kSyncBits + 8 * (low_ ? kMostLowBytes : kMostFullBytes)) {
      showBitsAndSync();
      error({begin_, at.end}, U::kClassWrongLength);
      open_ = false;
      return std::nullopt;
    }
  }
  return std::nullopt;
}

std::optional<UsbPacket> UsbPacketReader::stuffingError() {
  for (uint64_t i = 0; i < kOnesTooMany; ++i) {
    if (!take(i == 0 ? 0 : 1, {nominal(i), nominal(i + 1)})) {
      open_ = false;
      return std::nullopt;
    }
  }
  open_ = false;
  if (bits_.size() < kSyncBits) return std::nullopt;
  const UsbSpan seventh{nominal(kOnesTooMany), nominal(kOnesTooMany + 1)};
  UsbPacket packet{.begin = begin_, .end = seventh.end, .low = low_, .damaged = true, .pid = checkedPid()};
  showBitsAndSync();
  showPid();
  error(seventh, U::kClassStuffingError);
  putItems(packet, {seventh.end - 1, seventh.end});
  return packet;
}

std::vector<uint8_t> UsbPacketReader::bytes() const {
  std::vector<uint8_t> out((bits_.size() - kSyncBits) / 8, 0);
  for (size_t i = 0; i < out.size() * 8; ++i) {
    out[i / 8] = static_cast<uint8_t>(out[i / 8] | bits_[kSyncBits + i].value << i % 8);
  }
  return out;
}

std::optional<UsbPid> UsbPacketReader::checkedPid() const {
  if (bits_.size() < kPidEnd) return std::nullopt;
  uint32_t byte = 0;
  for (uint32_t i = 0; i < 8; ++i) byte |= uint32_t{bits_[kSyncBits + i].value} << i;
  if ((byte >> 4) != (~byte & 15u) || (byte & 15u) == 0) return std::nullopt;
  return static_cast<UsbPid>(byte & 15u);
}

void UsbPacketReader::field(size_t first, size_t last, uint32_t cls, uint64_t value) {
  const UsbSpan at = bits(first, last);
  out_.emit(at.begin, at.end, U::kRowFields, cls, value);
}

void UsbPacketReader::error(UsbSpan at, uint32_t cls) { out_.emit(at.begin, at.end, U::kRowErrors, cls, 0); }

void UsbPacketReader::text(UsbSpan at, uint32_t row, uint32_t cls, std::string_view shown) {
  out_.emitBytes(at.begin, at.end, row, cls, {reinterpret_cast<const uint8_t*>(shown.data()), shown.size()});
}

void UsbPacketReader::showBitsAndSync() {
  if (showBits_) {
    for (const Bit& bit : bits_) out_.emit(bit.at.begin, bit.at.end, U::kRowBits, U::kClassBit, bit.value);
  }
  if (bits_.size() >= kSyncBits) field(0, kSyncBits - 1, U::kClassSync, 0);
}

void UsbPacketReader::showPid() {
  if (const auto pid = checkedPid()) field(kSyncBits, kPidEnd - 1, U::kClassPid + static_cast<uint32_t>(*pid), 0);
}

std::optional<UsbPacket> UsbPacketReader::finishPreamble() {
  open_ = false;
  UsbPacket packet{.begin = begin_, .end = bits_.back().at.end, .pid = UsbPid::pre};
  showBitsAndSync();
  showPid();
  text({packet.begin, packet.end}, U::kRowPackets, U::kClassPacket, usbPidName(UsbPid::pre));
  putItems(packet, {packet.end - 1, packet.end});
  return packet;
}

std::optional<UsbPacket> UsbPacketReader::endOfPacket(uint64_t se0Begin, uint64_t se0End, bool idleAfter) {
  if (!open_ || !rateKnown_) {
    open_ = false;
    return std::nullopt;
  }
  const uint64_t count = bitsUntil(se0Begin);
  if (count > kOnesTooMany) return stuffingError();
  if (count > 0) {
    auto ended = takeRun(se0Begin, count);
    if (!open_) return ended;
  }
  open_ = false;
  if (bits_.size() < kSyncBits) return std::nullopt;
  // WHY: Hubs may stretch last bit by one bit time (dribble), which is no data.
  if ((bits_.size() - kSyncBits) % 8 == 1 && bits_.back().value == 1) bits_.pop_back();

  UsbPacket packet{.begin = begin_, .end = se0End, .low = low_, .damaged = true, .pid = checkedPid()};
  showBitsAndSync();
  const std::vector<uint8_t> all = bytes();
  if (bits_.size() < kPidEnd) {
    error({packet.begin, packet.end}, U::kClassWrongLength);
  } else if (!packet.pid) {
    const bool reserved = all[0] == 0xF0;
    error(bits(kSyncBits, kPidEnd - 1), reserved ? U::kClassReservedPid : U::kClassWrongPidCheck);
  } else {
    showPid();
    if (!idleAfter) {
      error({se0Begin, se0End}, U::kClassWrongEndOfPacket);
    } else if ((bits_.size() - kSyncBits) % 8 != 0 || !lengthRight(*packet.pid, all.size() - 1)) {
      const bool partByte = (bits_.size() - kSyncBits) % 8 != 0;
      error({packet.begin, packet.end}, partByte ? U::kClassIncompleteByte : U::kClassWrongLength);
      out_.emit(se0Begin, se0End, U::kRowFields, U::kClassEndOfPacket, 0);
    } else {
      packet.damaged = false;
      showContent(packet, all);
      out_.emit(se0Begin, se0End, U::kRowFields, U::kClassEndOfPacket, 0);
    }
  }
  putItems(packet, {se0End - 1, se0End});
  return packet;
}

void UsbPacketReader::showContent(UsbPacket& packet, const std::vector<uint8_t>& all) {
  const UsbPid pid = *packet.pid;
  std::string shown(usbPidName(pid));
  if (usbIsToken(pid)) {
    const uint32_t word = uint32_t{all[1]} | uint32_t{all[2]} << 8;
    if (pid == UsbPid::sof) {
      field(16, 26, U::kClassFrame, word & 0x7FF);
      shown += std::format(" {}", display_text::withThousands(word & 0x7FF));
    } else {
      packet.address = word & 0x7F;
      packet.endpoint = word >> 7 & 0xF;
      field(16, 22, U::kClassAddress, packet.address);
      field(23, 26, U::kClassEndpoint, packet.endpoint);
      shown += std::format(" {}.{}", packet.address, packet.endpoint);
    }
    field(27, 31, U::kClassCrc5, word >> 11);
    if (usbCrc(std::span(all).subspan(1), 11, 0x14, 0x1F) != word >> 11) {
      error(bits(27, 31), U::kClassWrongCrc5);
      packet.damaged = true;
    }
  } else if (usbIsData(pid)) {
    packet.payload.assign(all.begin() + 1, all.end() - 2);
    for (size_t i = 0; i < packet.payload.size(); ++i) {
      packet.payloadAt.push_back(bits(16 + 8 * i, 23 + 8 * i));
      field(16 + 8 * i, 23 + 8 * i, U::kClassByte, packet.payload[i]);
    }
    const size_t crc = 16 + 8 * packet.payload.size();
    const uint32_t said = uint32_t{all[all.size() - 2]} | uint32_t{all.back()} << 8;
    field(crc, crc + 15, U::kClassCrc16, said);
    const auto length = static_cast<uint32_t>(8 * packet.payload.size());
    if (usbCrc(packet.payload, length, 0xA001, 0xFFFF) != said) {
      error(bits(crc, crc + 15), U::kClassWrongCrc16);
      packet.damaged = true;
    }
    shown += std::format(": {}", usbHexBytes(packet.payload));
  }
  text({packet.begin, packet.end}, U::kRowPackets, U::kClassPacket, shown);
}

void UsbPacketReader::putItems(const UsbPacket& packet, UsbSpan boundary) {
  const std::vector<uint8_t> all = bytes();
  packets_.put(packet.begin, packet.begin + 1, plugin::kItemBegin, all.empty() ? 0 : all[0]);
  for (size_t i = 0; i < all.size(); ++i) {
    const UsbSpan at = bits(kSyncBits + 8 * i, kSyncBits + 8 * i + 7);
    packets_.put(at.begin, at.end, plugin::kItemData, all[i]);
  }
  packets_.put(boundary.begin, boundary.end, plugin::kItemBoundary, 0, packet.damaged ? plugin::kItemDamaged : 0);
}

void UsbPacketReader::cut(uint64_t samples) {
  if (!open_) return;
  open_ = false;
  if (bits_.size() < kSyncBits) return;
  const UsbPacket packet{.begin = begin_, .end = samples, .damaged = true};
  showBitsAndSync();
  showPid();
  error({begin_, samples}, U::kClassPacketCut);
  putItems(packet, {samples - 1, samples});
}

}
