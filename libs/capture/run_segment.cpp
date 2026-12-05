/*
 * SPDX-License-Identifier: MIT
 */

#include "run_segment.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <format>
#include <new>

namespace bitoscope::capture {

namespace {

constexpr uint8_t kCountMore = 0x80;
constexpr uint8_t kCountBits = 0x7F;
constexpr unsigned kCountShift = 7;
constexpr unsigned kCountLimitShift = 63;
constexpr size_t kRepeatWorthBytes = 4;

class Writer {
 public:
  explicit Writer(std::span<uint8_t> out) : out_(out) {}

  bool put(uint8_t byte) {
    if (used_ == out_.size()) return false;
    out_[used_++] = byte;
    return true;
  }

  bool putCount(uint64_t count) {
    while (count >= kCountMore) {
      if (!put(static_cast<uint8_t>(count | kCountMore))) return false;
      count >>= kCountShift;
    }
    return put(static_cast<uint8_t>(count));
  }

  bool putBytes(std::span<const uint8_t> bytes) {
    if (out_.size() - used_ < bytes.size()) return false;
    std::memcpy(out_.data() + used_, bytes.data(), bytes.size());
    used_ += bytes.size();
    return true;
  }

  size_t used() const { return used_; }

 private:
  std::span<uint8_t> out_;
  size_t used_ = 0;
};

bool isRunByte(uint8_t byte) { return byte == kRunTagZero || byte == kRunTagOne; }

bool repeatStarts(std::span<const uint8_t> bytes, size_t at) {
  if (bytes.size() - at < kRepeatWorthBytes) return false;
  for (size_t i = 1; i < kRepeatWorthBytes; ++i) {
    if (bytes[at + i] != bytes[at]) return false;
  }
  return true;
}

std::expected<uint64_t, std::string> readCount(std::span<const uint8_t> stored, size_t& at) {
  uint64_t count = 0;
  for (unsigned shift = 0;; shift += kCountShift) {
    if (at == stored.size()) return std::unexpected(std::format("run segment ends inside count at byte {}", at));
    if (shift > kCountLimitShift) return std::unexpected(std::format("run segment count too long at byte {}", at));
    const uint8_t byte = stored[at++];
    count |= static_cast<uint64_t>(byte & kCountBits) << shift;
    if ((byte & kCountMore) == 0) return count;
  }
}

struct Token {
  uint8_t tag = 0;
  uint8_t value = 0;
  uint64_t count = 0;
  std::span<const uint8_t> literal;
  size_t end = 0;
};

std::expected<Token, std::string> parseToken(std::span<const uint8_t> stored, size_t at) {
  Token token;
  token.tag = stored[at++];
  if (!isRunByte(token.tag) && token.tag != kRunTagLiteral && token.tag != kRunTagRepeat) {
    return std::unexpected(std::format("run segment has unknown tag {:#04x} at byte {}", token.tag, at - 1));
  }
  token.value = token.tag;
  if (token.tag == kRunTagRepeat) {
    if (at == stored.size()) return std::unexpected(std::string("run segment ends inside repeated byte"));
    token.value = stored[at++];
  }
  const auto count = readCount(stored, at);
  if (!count) return std::unexpected(count.error());
  token.count = *count;
  if (token.tag == kRunTagLiteral) {
    if (token.count > stored.size() - at) return std::unexpected(std::string("run segment ends inside literal bytes"));
    token.literal = stored.subspan(at, static_cast<size_t>(token.count));
    at += static_cast<size_t>(token.count);
  }
  token.end = at;
  return token;
}

inline bool scanToken(std::span<const uint8_t> stored, size_t at, Token& token) {
  const size_t size = stored.size();
  token.tag = stored[at++];
  token.value = token.tag;
  if (token.tag == kRunTagRepeat) {
    if (at == size) return false;
    token.value = stored[at++];
  } else if (!isRunByte(token.tag) && token.tag != kRunTagLiteral) {
    return false;
  }
  uint64_t count = 0;
  for (unsigned shift = 0;; shift += kCountShift) {
    if (at == size || shift > kCountLimitShift) return false;
    const uint8_t byte = stored[at++];
    count |= static_cast<uint64_t>(byte & kCountBits) << shift;
    if ((byte & kCountMore) == 0) break;
  }
  token.count = count;
  if (token.tag == kRunTagLiteral) {
    if (count > size - at) return false;
    token.literal = stored.subspan(at, static_cast<size_t>(count));
    at += static_cast<size_t>(count);
  }
  token.end = at;
  return true;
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

std::optional<size_t> encodeRunSegment(std::span<const uint8_t> canonical, std::span<uint8_t> stored) {
  Writer writer(stored);
  size_t at = 0;
  while (at < canonical.size()) {
    size_t end = at + 1;
    if (isRunByte(canonical[at])) {
      while (end < canonical.size() && canonical[end] == canonical[at]) ++end;
      if (!writer.put(canonical[at]) || !writer.putCount(end - at)) return std::nullopt;
    } else if (repeatStarts(canonical, at)) {
      while (end < canonical.size() && canonical[end] == canonical[at]) ++end;
      if (!writer.put(kRunTagRepeat) || !writer.put(canonical[at]) || !writer.putCount(end - at)) return std::nullopt;
    } else {
      while (end < canonical.size() && !isRunByte(canonical[end]) && !repeatStarts(canonical, end)) ++end;
      if (!writer.put(kRunTagLiteral) || !writer.putCount(end - at) ||
          !writer.putBytes(canonical.subspan(at, end - at))) {
        return std::nullopt;
      }
    }
    at = end;
  }
  return writer.used();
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

std::expected<RunSegmentSplit, std::string> splitRunSegment(std::span<const uint8_t> stored, uint64_t head_bytes) {
  try {
    RunSegmentSplit split;
    size_t in = 0;
    uint64_t position = 0;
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
      std::span<const uint8_t> literal;
      if (tag == kRunTagLiteral) {
        if (*count > stored.size() - in) return std::unexpected(std::string("run segment ends inside literal bytes"));
        literal = stored.subspan(in, static_cast<size_t>(*count));
        in += static_cast<size_t>(*count);
      }
      const auto put = [&](std::vector<uint8_t>& out, uint64_t n, std::span<const uint8_t> part) {
        if (tag == kRunTagRepeat) {
          appendRepeat(out, value, n);
        } else {
          appendToken(out, tag, n, part);
        }
      };
      if (position + *count <= head_bytes) {
        put(split.head, *count, literal);
      } else if (position >= head_bytes) {
        put(split.tail, *count, literal);
      } else {
        const uint64_t first = head_bytes - position;
        put(split.head, first, literal.empty() ? literal : literal.first(static_cast<size_t>(first)));
        put(split.tail, *count - first, literal.empty() ? literal : literal.subspan(static_cast<size_t>(first)));
      }
      position += *count;
    }
    if (position < head_bytes) {
      return std::unexpected(std::format("run segment holds {} bytes, cannot split at {}", position, head_bytes));
    }
    return split;
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::string("no memory to split run segment"));
  }
}

std::expected<void, std::string> takeRunSegmentHead(std::span<const uint8_t> stored, RunSegmentCursor& cursor,
                                                   uint64_t head_bytes, std::vector<uint8_t>& head) {
  try {
    Token token;
    while (head_bytes > 0) {
      size_t at = cursor.token;
      if (cursor.taken == 0) {
        const size_t whole_from = at;
        while (at < stored.size() && scanToken(stored, at, token) && token.count <= head_bytes) {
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
      if (!scanToken(stored, at, token)) {
        const auto failed = parseToken(stored, at);
        return std::unexpected(failed ? std::string("run segment token refused") : failed.error());
      }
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
  auto parsed = parseToken(stored, at);
  if (!parsed) return std::unexpected(parsed.error());
  token.literal = parsed->tag == kRunTagLiteral;
  token.value = parsed->value;
  token.count = parsed->count;
  token.bytes = parsed->literal;
  return parsed->end;
}

std::expected<uint64_t, std::string> measureRunSegment(std::span<const uint8_t> stored) {
  uint64_t bytes = 0;
  size_t at = 0;
  Token token;
  while (at < stored.size()) {
    if (!scanToken(stored, at, token)) {
      const auto failed = parseToken(stored, at);
      return std::unexpected(failed ? std::string("run segment token refused") : failed.error());
    }
    bytes += token.count;
    at = token.end;
  }
  return bytes;
}

}
