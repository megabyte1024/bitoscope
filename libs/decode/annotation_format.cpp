/*
 * SPDX-License-Identifier: MIT
 */

#include "annotation_format.h"

#include <algorithm>
#include <cstdlib>
#include <format>

namespace bitoscope::decode {

namespace {

constexpr uint32_t kValueBits = 64;
constexpr uint32_t kValueHexDigits = kValueBits / 4;

std::string formatHex(uint64_t value, uint32_t digits) { return std::format("0x{:0{}X}", value, digits); }

uint32_t bitsFromOption(const ValueFormat& format, const OptionMap& options) {
  const auto it = options.find(format.hex_digits_option);
  const int64_t bits = it == options.end() ? 0 : std::strtoll(it->second.c_str(), nullptr, 10);
  return static_cast<uint32_t>(std::clamp<int64_t>(bits, 0, kValueBits));
}

uint32_t hexDigits(const ValueFormat& format, const OptionMap& options) {
  if (format.hex_digits_option.empty()) return (std::min)(format.hex_min_digits, kValueHexDigits);
  return (bitsFromOption(format, options) + 3) / 4;
}

uint32_t byteDigits(const ValueFormat& format, const OptionMap& options) {
  const uint32_t digits = hexDigits(format, options);
  return digits == 0 ? 2 : (digits + 1) / 2 * 2;
}

std::string styledHex(uint64_t value, uint32_t digits, HexStyle style) {
  std::string text = std::format("{:0{}X}", value, digits);
  if (text.size() % 2 != 0) text.insert(text.begin(), '0');
  switch (style) {
  case HexStyle::Prefixed:
    return std::format("0x{}", text);
  case HexStyle::Suffixed:
    return std::format("{}h", text);
  case HexStyle::Bare:
    break;
  }
  return text;
}

char escapeOf(uint8_t byte) {
  switch (byte) {
  case 0x07: return 'a';
  case 0x08: return 'b';
  case 0x09: return 't';
  case 0x0A: return 'n';
  case 0x0B: return 'v';
  case 0x0C: return 'f';
  case 0x0D: return 'r';
  default: return 0;
  }
}

std::string asciiText(uint8_t byte) {
  constexpr char kBackslash = 92;
  constexpr char kQuote = 39;
  if (byte == kQuote || byte == kBackslash) return std::string{kQuote, kBackslash, static_cast<char>(byte), kQuote};
  if (byte > 0x20 && byte < 0x7F) return std::string{kQuote, static_cast<char>(byte), kQuote};
  if (const char escape = escapeOf(byte); escape != 0) return std::string{kQuote, kBackslash, escape, kQuote};
  return std::format("[{:02X}]", byte);
}

std::string nOfMText(const AnnotationClass& cls, uint64_t value, const char* unit) {
  const auto n = static_cast<uint32_t>(value & 0xFFFFFFFFu);
  const auto m = static_cast<uint32_t>(value >> 32);
  return cls.name.empty() ? std::format("{} of {}", n, m) : std::format("{} ({} of {} {})", cls.name, n, m, unit);
}

std::string bytesText(std::span<const uint8_t> bytes, HexStyle style) {
  std::string text;
  for (const uint8_t byte : bytes) {
    if (!text.empty()) text += ' ';
    text += styledHex(byte, 2, style);
  }
  return text;
}

bool isContinuation(uint8_t byte) { return (byte & 0xC0) == 0x80; }

size_t printableUtf8Length(std::span<const uint8_t> bytes) {
  constexpr uint32_t kFirstPrintableBeyondAscii = 0xA0;
  constexpr uint32_t kFirstSurrogate = 0xD800;
  constexpr uint32_t kLastSurrogate = 0xDFFF;
  constexpr uint32_t kLastCodePoint = 0x10FFFF;
  const uint8_t lead = bytes.front();
  const size_t length = (lead & 0xE0) == 0xC0 ? 2 : (lead & 0xF0) == 0xE0 ? 3 : (lead & 0xF8) == 0xF0 ? 4 : 0;
  if (length == 0 || bytes.size() < length) return 0;
  uint32_t point = lead & (0x7Fu >> length);
  for (const uint8_t byte : bytes.subspan(1, length - 1)) {
    if (!isContinuation(byte)) return 0;
    point = (point << 6) | (byte & 0x3Fu);
  }
  constexpr uint32_t kSmallestOfLength[5]{0, 0, 0x80, 0x800, 0x10000};
  const bool shortest = point >= kSmallestOfLength[length];
  const bool surrogate = point >= kFirstSurrogate && point <= kLastSurrogate;
  return shortest && !surrogate && point >= kFirstPrintableBeyondAscii && point <= kLastCodePoint ? length : 0;
}

std::string readableText(std::span<const uint8_t> bytes) {
  std::string text;
  while (!bytes.empty()) {
    const uint8_t byte = bytes.front();
    size_t taken = 1;
    if (byte >= 0x20 && byte < 0x7F) {
      text += static_cast<char>(byte);
    } else if (const size_t length = printableUtf8Length(bytes); length > 0) {
      text.append(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(length));
      taken = length;
    } else if (const char escape = escapeOf(byte); escape != 0) {
      text += std::format("\\{}", escape);
    } else {
      text += std::format("[{:02X}]", byte);
    }
    bytes = bytes.subspan(taken);
  }
  return text;
}

std::string valueOfBytes(const AnnotationClass& cls, std::span<const uint8_t> bytes, HexStyle style) {
  return cls.format.bytes_are_text ? readableText(bytes) : bytesText(bytes, style);
}

const AnnotationClass* classOf(const std::vector<AnnotationClass>& classes, uint32_t id) {
  for (const AnnotationClass& cls : classes) {
    if (cls.id == id) return &cls;
  }
  return nullptr;
}

std::string withName(const AnnotationClass& cls, const std::string& formatted) {
  if (formatted.empty()) return cls.name;
  if (cls.name.empty()) return formatted;
  return std::format("{}: {}", cls.name, formatted);
}

}

std::string formatAnnotation(const AnnotationClass& cls, uint64_t value, const OptionMap& options) {
  std::string formatted;
  switch (cls.format.kind) {
  case ValueFormatKind::None:
  case ValueFormatKind::Bytes:
    break;
  case ValueFormatKind::Hex:
    formatted = formatHex(value, hexDigits(cls.format, options));
    break;
  case ValueFormatKind::Address7:
    formatted = formatHex(value, 2);
    break;
  case ValueFormatKind::Decimal:
    formatted = std::format("{}", value);
    break;
  case ValueFormatKind::NOfM:
    return nOfMText(cls, value, "bits");
  case ValueFormatKind::NOfMBytes:
    return nOfMText(cls, value, "bytes");
  }
  return withName(cls, formatted);
}

std::string formatAnnotation(const AnnotationClass& cls, uint64_t value, const OptionMap& options,
                             const NumberFormat& format) {
  std::string formatted;
  switch (cls.format.kind) {
  case ValueFormatKind::None:
  case ValueFormatKind::Bytes:
    break;
  case ValueFormatKind::Hex:
    if (format.data == DataFormat::Dec) {
      formatted = std::format("{}", value);
    } else if (format.data == DataFormat::Ascii && value <= 0xFF) {
      formatted = asciiText(static_cast<uint8_t>(value));
    } else {
      formatted = styledHex(value, byteDigits(cls.format, options), format.style);
    }
    break;
  case ValueFormatKind::Address7:
    formatted = format.data == DataFormat::Dec ? std::format("{}", value) : styledHex(value, 2, format.style);
    break;
  case ValueFormatKind::Decimal:
    formatted = std::format("{}", value);
    break;
  case ValueFormatKind::NOfM:
    return nOfMText(cls, value, "bits");
  case ValueFormatKind::NOfMBytes:
    return nOfMText(cls, value, "bytes");
  }
  return withName(cls, formatted);
}

std::string formatAnnotation(const std::vector<AnnotationClass>& classes, const Annotation& annotation,
                             const OptionMap& options) {
  for (const AnnotationClass& cls : classes) {
    if (cls.id == annotation.cls) return formatAnnotation(cls, annotation.value, options);
  }
  return std::format("<unknown annotation class {}>", annotation.cls);
}

std::string formatAnnotation(const std::vector<AnnotationClass>& classes, const Annotation& annotation,
                             const OptionMap& options, const NumberFormat& format) {
  for (const AnnotationClass& cls : classes) {
    if (cls.id == annotation.cls) return formatAnnotation(cls, annotation.value, options, format);
  }
  return std::format("<unknown annotation class {}>", annotation.cls);
}

std::string formatByte(uint8_t byte, const NumberFormat& format) {
  switch (format.data) {
  case DataFormat::Dec:
    return std::format("{}", byte);
  case DataFormat::Ascii:
    return asciiText(byte);
  case DataFormat::Hex:
    break;
  }
  return styledHex(byte, 2, format.style);
}

bool takesDataFormat(const AnnotationClass& cls) {
  return cls.format.kind == ValueFormatKind::Hex || cls.format.kind == ValueFormatKind::Address7;
}

bool showsBytes(const std::vector<AnnotationClass>& classes, uint32_t cls) {
  const AnnotationClass* found = classOf(classes, cls);
  return found != nullptr && found->format.kind == ValueFormatKind::Bytes;
}

std::string formatAnnotation(const std::vector<AnnotationClass>& classes, const Annotation& annotation,
                             const OptionMap& options, std::span<const uint8_t> bytes) {
  const AnnotationClass* cls = classOf(classes, annotation.cls);
  if (cls == nullptr || cls->format.kind != ValueFormatKind::Bytes) return formatAnnotation(classes, annotation, options);
  return withName(*cls, valueOfBytes(*cls, bytes, HexStyle::Bare));
}

std::string formatAnnotation(const std::vector<AnnotationClass>& classes, const Annotation& annotation,
                             const OptionMap& options, const NumberFormat& format, std::span<const uint8_t> bytes) {
  const AnnotationClass* cls = classOf(classes, annotation.cls);
  if (cls == nullptr || cls->format.kind != ValueFormatKind::Bytes) {
    return formatAnnotation(classes, annotation, options, format);
  }
  return withName(*cls, valueOfBytes(*cls, bytes, format.style));
}

}
