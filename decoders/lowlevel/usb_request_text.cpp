/*
 * SPDX-License-Identifier: MIT
 */

#include "usb_request_text.h"

#include <cstddef>
#include <format>
#include <string_view>

#include "numbers_as_text.h"
#include "usb_packet.h"

namespace bitoscope::decoders_lowlevel {

namespace {

enum Request : uint8_t {
  kGetStatus = 0,
  kClearFeature = 1,
  kSetFeature = 3,
  kSetAddress = 5,
  kGetDescriptor = 6,
  kSetDescriptor = 7,
  kGetConfiguration = 8,
  kSetConfiguration = 9,
  kGetInterface = 10,
  kSetInterface = 11,
  kSynchFrame = 12,
};

enum Descriptor : uint8_t {
  kDevice = 1,
  kConfiguration = 2,
  kString = 3,
  kInterface = 4,
  kEndpoint = 5,
  kDeviceQualifier = 6,
  kOtherSpeed = 7,
  kInterfacePower = 8,
};

constexpr uint8_t kToInterface = 1;
constexpr uint8_t kToEndpoint = 2;

uint16_t wordAt(std::span<const uint8_t> bytes, size_t at) {
  return static_cast<uint16_t>(bytes[at] | bytes[at + 1] << 8);
}

std::string recipientOf(uint8_t type, uint16_t index) {
  switch (type & 0x1F) {
    case 0: return "device";
    case kToInterface: return std::format("interface {}", index & 0xFF);
    case kToEndpoint: return std::format("endpoint 0x{:02X}", index & 0xFF);
    default: return "other";
  }
}

std::string featureOf(uint8_t type, uint16_t value) {
  const uint8_t recipient = type & 0x1F;
  if (recipient == kToEndpoint && value == 0) return "ENDPOINT_HALT";
  if (recipient == 0 && value == 1) return "DEVICE_REMOTE_WAKEUP";
  if (recipient == 0 && value == 2) return "TEST_MODE";
  return std::format("feature {}", value);
}

std::string askedDescriptor(uint16_t value) {
  const uint8_t type = static_cast<uint8_t>(value >> 8);
  const uint8_t index = static_cast<uint8_t>(value);
  switch (type) {
    case kDevice: return "device";
    case kDeviceQualifier: return "device qualifier";
    case kConfiguration: return std::format("configuration {}", index);
    case kString: return std::format("string {}", index);
    case kInterface: return std::format("interface {}", index);
    case kEndpoint: return std::format("endpoint {}", index);
    case kOtherSpeed: return std::format("other speed configuration {}", index);
    case kInterfacePower: return std::format("interface power {}", index);
    default: return std::format("type 0x{:02X} {}", type, index);
  }
}

std::string standardText(const UsbSetup& setup) {
  const uint8_t type = setup[0];
  const uint16_t value = wordAt(setup, 2);
  const uint16_t index = wordAt(setup, 4);
  switch (setup[1]) {
    case kGetStatus: return std::format("GET_STATUS of {}", recipientOf(type, index));
    case kClearFeature:
      return std::format("CLEAR_FEATURE {} of {}", featureOf(type, value), recipientOf(type, index));
    case kSetFeature: return std::format("SET_FEATURE {} of {}", featureOf(type, value), recipientOf(type, index));
    case kSetAddress: return std::format("SET_ADDRESS {}", value);
    case kGetDescriptor:
    case kSetDescriptor: {
      std::string text = std::format("{}_DESCRIPTOR {}", setup[1] == kGetDescriptor ? "GET" : "SET",
                                     askedDescriptor(value));
      if (value >> 8 == kString && index != 0) text += std::format(", language 0x{:04X}", index);
      if ((type & 0x1F) == kToInterface) text += std::format(" of {}", recipientOf(type, index));
      return std::format("{}, {}", text, usbByteCount(usbLengthOf(setup)));
    }
    case kGetConfiguration: return "GET_CONFIGURATION";
    case kSetConfiguration: return std::format("SET_CONFIGURATION {}", value);
    case kGetInterface: return std::format("GET_INTERFACE {}", index);
    case kSetInterface: return std::format("SET_INTERFACE {}, alternate {}", index, value);
    case kSynchFrame: return std::format("SYNCH_FRAME of {}", recipientOf(type, index));
    default:
      return std::format("standard request 0x{:02X}, value 0x{:04X}, index 0x{:04X}, {}", setup[1], value, index,
                         usbByteCount(usbLengthOf(setup)));
  }
}

std::string bcd(uint16_t value) { return std::format("{:X}.{:02X}", value >> 8, value & 0xFF); }

std::string counted(uint32_t count, std::string_view what) {
  return std::format("{} {}{}", count, what, count == 1 ? "" : "s");
}

std::string utf8Of(uint32_t code) {
  std::string text;
  if (code < 0x80) {
    text += static_cast<char>(code);
    return text;
  }
  const uint32_t more = code < 0x800 ? 1 : code < 0x10000 ? 2 : 3;
  text += static_cast<char>((0xFF00u >> (more + 1) & 0xFF) | code >> 6 * more);
  for (uint32_t i = more; i > 0; --i) text += static_cast<char>(0x80 | (code >> 6 * (i - 1) & 0x3F));
  return text;
}

std::string unicodeText(std::span<const uint8_t> bytes) {
  std::string text;
  for (size_t at = 2; at + 1 < bytes.size(); at += 2) {
    uint32_t code = wordAt(bytes, at);
    if (code >= 0xD800 && code < 0xDC00 && at + 3 < bytes.size() && (wordAt(bytes, at + 2) & 0xFC00) == 0xDC00) {
      code = 0x10000 + ((code - 0xD800) << 10) + (wordAt(bytes, at + 2) - 0xDC00);
      at += 2;
    } else if (code >= 0xD800 && code < 0xE000) {
      code = '?';
    }
    text += utf8Of(code);
  }
  return text;
}

class Fields {
 public:
  explicit Fields(std::span<const uint8_t> bytes) : bytes_(bytes) {}

  bool has(size_t at, size_t size = 1) const { return at + size <= bytes_.size(); }
  uint8_t byte(size_t at) const { return bytes_[at]; }
  uint16_t word(size_t at) const { return wordAt(bytes_, at); }

  void add(std::string_view field) {
    if (!text_.empty()) text_ += ", ";
    text_ += field;
  }
  const std::string& text() const { return text_; }

 private:
  std::span<const uint8_t> bytes_;
  std::string text_;
};

void addDevice(Fields& f, bool qualifier) {
  if (f.has(2, 2)) f.add(std::format("USB {}", bcd(f.word(2))));
  if (f.has(4)) f.add(std::format("class 0x{:02X}", f.byte(4)));
  if (f.has(7)) f.add(std::format("max packet {}", f.byte(7)));
  if (qualifier) {
    if (f.has(8)) f.add(counted(f.byte(8), "configuration"));
    return;
  }
  if (f.has(8, 2)) f.add(std::format("vendor 0x{:04X}", f.word(8)));
  if (f.has(10, 2)) f.add(std::format("product 0x{:04X}", f.word(10)));
  if (f.has(12, 2)) f.add(std::format("device {}", bcd(f.word(12))));
  if (f.has(17)) f.add(counted(f.byte(17), "configuration"));
}

void addConfiguration(Fields& f) {
  if (f.has(2, 2)) f.add(std::format("total {}", usbByteCount(f.word(2))));
  if (f.has(4)) f.add(counted(f.byte(4), "interface"));
  if (f.has(7)) {
    f.add((f.byte(7) & 0x40) != 0 ? "self powered" : "bus powered");
    if ((f.byte(7) & 0x20) != 0) f.add("remote wakeup");
  }
  if (f.has(8)) f.add(std::format("{} mA", 2 * f.byte(8)));
}

void addInterface(Fields& f) {
  if (f.has(4)) f.add(counted(f.byte(4), "endpoint"));
  if (f.has(5)) f.add(std::format("class 0x{:02X}", f.byte(5)));
  if (f.has(6)) f.add(std::format("subclass 0x{:02X}", f.byte(6)));
  if (f.has(7)) f.add(std::format("protocol 0x{:02X}", f.byte(7)));
}

void addEndpoint(Fields& f) {
  static constexpr std::array<std::string_view, 4> kTransfers{"control", "isochronous", "bulk", "interrupt"};
  if (f.has(3)) f.add(kTransfers[f.byte(3) & 3]);
  if (f.has(4, 2)) f.add(std::format("max packet {}", f.word(4) & 0x7FF));
  if (f.has(6)) f.add(std::format("interval {}", f.byte(6)));
}

std::string headingOf(const Fields& f, uint8_t index) {
  switch (f.byte(1)) {
    case kDevice: return "Device descriptor";
    case kDeviceQualifier: return "Device qualifier descriptor";
    case kConfiguration:
    case kOtherSpeed: {
      std::string_view name = f.byte(1) == kConfiguration ? "Configuration" : "Other speed configuration";
      return f.has(5) ? std::format("{} descriptor {}", name, f.byte(5)) : std::format("{} descriptor", name);
    }
    case kString: return std::format("String descriptor {}", index);
    case kInterface:
      return f.has(3) ? std::format("Interface descriptor {}, alternate {}", f.byte(2), f.byte(3))
                      : std::string("Interface descriptor");
    case kEndpoint:
      return f.has(2) ? std::format("Endpoint descriptor 0x{:02X} {}", f.byte(2), f.byte(2) >= 0x80 ? "IN" : "OUT")
                      : std::string("Endpoint descriptor");
    default: return std::format("Descriptor type 0x{:02X}", f.byte(1));
  }
}

}

bool usbReadsToHost(const UsbSetup& setup) { return (setup[0] & 0x80) != 0; }

uint16_t usbLengthOf(const UsbSetup& setup) { return wordAt(setup, 6); }

bool usbHasDescriptors(const UsbSetup& setup) {
  const bool standardToDevice = (setup[0] & 0x7F) == 0;
  const uint8_t type = setup[3];
  const bool structured = (type >= kDevice && type <= kString) || type == kDeviceQualifier || type == kOtherSpeed;
  return standardToDevice && (setup[1] == kGetDescriptor || setup[1] == kSetDescriptor) && structured;
}

std::string usbRequestText(const UsbSetup& setup) {
  static constexpr std::array<std::string_view, 4> kTypes{"standard", "class", "vendor", "reserved"};
  const uint8_t type = (setup[0] >> 5) & 3;
  if (type == 0) return standardText(setup);
  return std::format("{} request 0x{:02X} to {}: value 0x{:04X}, index 0x{:04X}, {}", kTypes[type], setup[1],
                     recipientOf(setup[0], wordAt(setup, 4)), wordAt(setup, 2), wordAt(setup, 4),
                     usbByteCount(usbLengthOf(setup)));
}

std::string usbDescriptorText(std::span<const uint8_t> bytes, uint8_t index) {
  Fields f(bytes);
  const std::string heading = headingOf(f, index);
  switch (f.byte(1)) {
    case kDevice: addDevice(f, false); break;
    case kDeviceQualifier: addDevice(f, true); break;
    case kConfiguration:
    case kOtherSpeed: addConfiguration(f); break;
    case kInterface: addInterface(f); break;
    case kEndpoint: addEndpoint(f); break;
    case kString: {
      if (index != 0) {
        f.add(std::format("\"{}\"", unicodeText(bytes)));
        break;
      }
      std::string languages = "languages";
      for (size_t at = 2; f.has(at, 2); at += 2) {
        languages += std::format("{} 0x{:04X}", at == 2 ? "" : ",", f.word(at));
      }
      f.add(languages);
      break;
    }
    default: f.add(usbByteCount(bytes.size())); break;
  }
  if (bytes.size() < f.byte(0)) {
    return std::format("{}: {} of {}{}{}", heading, bytes.size(), usbByteCount(f.byte(0)),
                       f.text().empty() ? "" : ", ", f.text());
  }
  return std::format("{}: {}", heading, f.text());
}

}
