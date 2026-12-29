/*
 * SPDX-License-Identifier: MIT
 */

#include "run_segment.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <format>
#include <limits>
#include <new>

namespace bitoscope::capture {

namespace {

constexpr uint8_t kCountMore = 0x80;
constexpr uint8_t kCountBits = 0x7F;
constexpr unsigned kCountShift = 7;
constexpr unsigned kLastCountShift = 63;
constexpr uint8_t kMostInLastCountByte = 1;

bool isRunByte(uint8_t byte) { return byte == kRunTagZero || byte == kRunTagOne; }

enum class CountRead : uint8_t { Whole, Cut, TooLong };

inline CountRead takeCount(std::span<const uint8_t> stored, size_t& at, uint64_t& count) {
  count = 0;
  for (unsigned shift = 0;; shift += kCountShift) {
    if (at == stored.size()) return CountRead::Cut;
    const uint8_t byte = stored[at++];
    if (shift == kLastCountShift && byte > kMostInLastCountByte) return CountRead::TooLong;
    count |= static_cast<uint64_t>(byte & kCountBits) << shift;
    if ((byte & kCountMore) == 0) return CountRead::Whole;
  }
}

std::expected<uint64_t, std::string> readCount(std::span<const uint8_t> stored, size_t& at) {
  uint64_t count = 0;
  const CountRead read = takeCount(stored, at, count);
  if (read == CountRead::Cut) return std::unexpected(std::format("run segment ends inside count at byte {}", at));
  if (read == CountRead::TooLong) return std::unexpected(std::format("run segment count too long at byte {}", at));
  return count;
}

struct Token {
  uint8_t tag = 0;
  uint8_t value = 0;
  uint64_t count = 0;
  std::span<const uint8_t> literal;
  size_t end = 0;
};

enum class TokenRead : uint8_t { Whole, UnknownTag, CutRepeat, CutCount, LongCount, CutLiteral };

inline TokenRead scanToken(std::span<const uint8_t> stored, size_t at, Token& token) {
  const size_t size = stored.size();
  const auto ends = [&](TokenRead read) {
    token.end = at;
    return read;
  };
  token.tag = stored[at++];
  token.value = token.tag;
  if (token.tag == kRunTagRepeat) {
    if (at == size) return ends(TokenRead::CutRepeat);
    token.value = stored[at++];
  } else if (!isRunByte(token.tag) && token.tag != kRunTagLiteral) {
    return ends(TokenRead::UnknownTag);
  }
  const CountRead count = takeCount(stored, at, token.count);
  if (count != CountRead::Whole) return ends(count == CountRead::Cut ? TokenRead::CutCount : TokenRead::LongCount);
  if (token.tag == kRunTagLiteral) {
    if (token.count > size - at) return ends(TokenRead::CutLiteral);
    token.literal = stored.subspan(at, static_cast<size_t>(token.count));
    at += static_cast<size_t>(token.count);
  }
  return ends(TokenRead::Whole);
}

std::unexpected<std::string> refused(TokenRead read, const Token& token) {
  switch (read) {
    case TokenRead::UnknownTag:
      return std::unexpected(std::format("run segment has unknown tag {:#04x} at byte {}", token.tag, token.end - 1));
    case TokenRead::CutRepeat:
      return std::unexpected(std::string("run segment ends inside repeated byte"));
    case TokenRead::CutCount:
      return std::unexpected(std::format("run segment ends inside count at byte {}", token.end));
    case TokenRead::LongCount:
      return std::unexpected(std::format("run segment count too long at byte {}", token.end));
    case TokenRead::CutLiteral:
      return std::unexpected(std::string("run segment ends inside literal bytes"));
    case TokenRead::Whole:
      break;
  }
  return std::unexpected(std::string("run segment token refused"));
}

void appendCount(std::vector<uint8_t>& out, uint64_t count) {
  while (count >= kCountMore) {
    out.push_back(static_cast<uint8_t>(count | kCountMore));
    count >>= kCountShift;
  }
  out.push_back(static_cast<uint8_t>(count));
}

void appendRepeat(std::vector<uint8_t>& out, uint8_t value, uint64_t count) {
  out.push_back(kRunTagRepeat);
  out.push_back(value);
  appendCount(out, count);
}

void appendToken(std::vector<uint8_t>& out, uint8_t tag, uint64_t count, std::span<const uint8_t> literal) {
  out.push_back(tag);
  appendCount(out, count);
  out.insert(out.end(), literal.begin(), literal.end());
}

}

std::expected<void, std::string> decodeRunSegment(std::span<const uint8_t> stored, std::span<uint8_t> canonical) {
  size_t in = 0;
  size_t out = 0;
  while (in < stored.size()) {
    const uint8_t tag = stored[in++];
    if (!isRunByte(tag) && tag != kRunTagLiteral && tag != kRunTagRepeat) {
      return std::unexpected(std::format("run segment has unknown tag {:#04x} at byte {}", tag, in - 1));
    }
    uint8_t value = tag;
    if (tag == kRunTagRepeat) {
      if (in == stored.size()) return std::unexpected(std::string("run segment ends inside repeated byte"));
      value = stored[in++];
    }
    const auto count = readCount(stored, in);
    if (!count) return std::unexpected(count.error());
    if (*count > canonical.size() - out) {
      return std::unexpected(std::format("run segment holds more than {} bytes", canonical.size()));
    }
    if (tag == kRunTagLiteral) {
      if (*count > stored.size() - in) return std::unexpected(std::string("run segment ends inside literal bytes"));
      std::memcpy(canonical.data() + out, stored.data() + in, *count);
      in += *count;
    } else {
      std::memset(canonical.data() + out, value, *count);
    }
    out += *count;
  }
  if (out != canonical.size()) {
    return std::unexpected(std::format("run segment holds {} bytes, {} expected", out, canonical.size()));
  }
  return {};
}

std::expected<void, std::string> takeRunSegmentHead(std::span<const uint8_t> stored, RunSegmentCursor& cursor,
                                                   uint64_t head_bytes, std::vector<uint8_t>& head) {
  try {
    Token token;
    while (head_bytes > 0) {
      size_t at = cursor.token;
      if (cursor.taken == 0) {
        const size_t whole_from = at;
        while (at < stored.size() && scanToken(stored, at, token) == TokenRead::Whole && token.count <= head_bytes) {
          head_bytes -= token.count;
          at = token.end;
        }
        head.insert(head.end(), stored.begin() + static_cast<std::ptrdiff_t>(whole_from),
                    stored.begin() + static_cast<std::ptrdiff_t>(at));
        cursor.token = at;
        if (head_bytes == 0) break;
      }
      if (at >= stored.size()) {
        return std::unexpected(std::format("run segment ends {} bytes short of head", head_bytes));
      }
      if (const TokenRead read = scanToken(stored, at, token); read != TokenRead::Whole) return refused(read, token);
      if (cursor.taken >= token.count) return std::unexpected(std::string("run segment cursor past its token"));
      const uint64_t take = (std::min)(token.count - cursor.taken, head_bytes);
      if (token.tag == kRunTagRepeat) {
        appendRepeat(head, token.value, take);
      } else if (token.tag == kRunTagLiteral) {
        appendToken(head, token.tag, take,
                    token.literal.subspan(static_cast<size_t>(cursor.taken), static_cast<size_t>(take)));
      } else {
        appendToken(head, token.tag, take, {});
      }
      head_bytes -= take;
      cursor.taken += take;
      if (cursor.taken == token.count) {
        cursor.token = token.end;
        cursor.taken = 0;
      }
    }
    return {};
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::string("no memory to take run segment head"));
  }
}

std::expected<size_t, std::string> readRunToken(std::span<const uint8_t> stored, size_t at, RunToken& token) {
  if (at >= stored.size()) return std::unexpected(std::format("run segment has no token at byte {}", at));
  Token found;
  if (const TokenRead read = scanToken(stored, at, found); read != TokenRead::Whole) return refused(read, found);
  token.literal = found.tag == kRunTagLiteral;
  token.value = found.value;
  token.count = found.count;
  token.bytes = found.literal;
  return found.end;
}

std::expected<uint64_t, std::string> measureRunSegment(std::span<const uint8_t> stored) {
  uint64_t bytes = 0;
  size_t at = 0;
  Token token;
  while (at < stored.size()) {
    if (const TokenRead read = scanToken(stored, at, token); read != TokenRead::Whole) return refused(read, token);
    if (token.count > (std::numeric_limits<uint64_t>::max)() - bytes) {
      return std::unexpected(std::format("run segment holds more bytes than 64 bits count, at byte {}", at));
    }
    bytes += token.count;
    at = token.end;
  }
  return bytes;
}

}
