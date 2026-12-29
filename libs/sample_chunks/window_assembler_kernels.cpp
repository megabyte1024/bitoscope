/*
 * SPDX-License-Identifier: MIT
 */

#include "window_assembler_kernels.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>

#include "sample_window.h"

#ifndef BITOSCOPE_WINDOW_ASSEMBLER_SIMD
#if defined(__SSSE3__) || defined(_M_X64)
#define BITOSCOPE_WINDOW_ASSEMBLER_SIMD 1
#else
#define BITOSCOPE_WINDOW_ASSEMBLER_SIMD 0
#endif
#endif

#if BITOSCOPE_WINDOW_ASSEMBLER_SIMD
#include <tmmintrin.h>
#endif

#if defined(_MSC_VER)
#define BITOSCOPE_FASTER_WHEN_NOT_INLINED __declspec(noinline)
#else
#define BITOSCOPE_FASTER_WHEN_NOT_INLINED [[gnu::noinline]]
#endif

namespace bitoscope::host::assembler_kernels {

namespace {

constexpr size_t kChannelMajorStage = 8192;

inline constexpr uint64_t transpose8x8(uint64_t x) {
  uint64_t t = (x ^ (x >> 7)) & 0x00AA00AA00AA00AAull;
  x = x ^ t ^ (t << 7);
  t = (x ^ (x >> 14)) & 0x0000CCCC0000CCCCull;
  x = x ^ t ^ (t << 14);
  t = (x ^ (x >> 28)) & 0x00000000F0F0F0F0ull;
  x = x ^ t ^ (t << 28);
  return x;
}

inline uint64_t gatherRows(const uint8_t* src, size_t stride) {
  uint64_t x = 0;
  for (unsigned k = 0; k < 8; ++k) {
    x |= static_cast<uint64_t>(src[k * stride]) << (8 * k);
  }
  return x;
}

inline void swapBlocks(uint64_t& a, uint64_t& b, unsigned shift, uint64_t mask) {
  const uint64_t t = ((a >> shift) ^ b) & mask;
  a ^= t << shift;
  b ^= t;
}
inline void transposeBytes8x8(std::array<uint64_t, 8>& x) {
  for (size_t i = 0; i < 4; ++i) swapBlocks(x[i], x[i + 4], 32, 0x00000000FFFFFFFFull);
  for (size_t i : {0, 1, 4, 5}) swapBlocks(x[i], x[i + 2], 16, 0x0000FFFF0000FFFFull);
  for (size_t i : {0, 2, 4, 6}) swapBlocks(x[i], x[i + 1], 8, 0x00FF00FF00FF00FFull);
}

inline void store8(uint8_t* dst, uint64_t v) {
  if constexpr (std::endian::native == std::endian::little) {
    std::memcpy(dst, &v, 8);
  } else {
    for (unsigned k = 0; k < 8; ++k) dst[k] = static_cast<uint8_t>((v >> (8 * k)) & 0xFFu);
  }
}

template <unsigned kBytesPerSample>
inline void loadRowsAllLanes(const uint8_t* g, std::array<uint64_t, kBytesPerSample>& rows) {
  if constexpr (kBytesPerSample == 1 && std::endian::native == std::endian::little) {
    std::memcpy(&rows[0], g, 8);
  } else {
    rows.fill(0);
    for (unsigned k = 0; k < 8; ++k) {
      const unsigned shift = 8 * k;
      const uint8_t* s = g + static_cast<size_t>(k) * kBytesPerSample;
      for (unsigned l = 0; l < kBytesPerSample; ++l) {
        rows[l] |= static_cast<uint64_t>(s[l]) << shift;
      }
    }
  }
}

template <unsigned kBytesPerSample>
inline void scalarStepsFixed(const CopyJob& job, uint32_t src_index, uint32_t dst_bit,
                             size_t steps) {
  static_assert(kBytesPerSample == 1 || kBytesPerSample == 2 || kBytesPerSample == 4);
  std::array<uint8_t*, 8 * kBytesPerSample> out{};
  for (uint32_t c = 0; c < job.num_channels; ++c) {
    out[c] = job.dst->channel(c).data() + dst_bit / 8;
  }
  const uint8_t* src = job.bytes.data() + static_cast<size_t>(src_index) * kBytesPerSample;
  for (size_t s = 0; s < steps; ++s, src += 64 * kBytesPerSample) {
    std::array<std::array<uint64_t, 8>, kBytesPerSample> x;
    for (unsigned j = 0; j < 8; ++j) {
      std::array<uint64_t, kBytesPerSample> rows;
      loadRowsAllLanes<kBytesPerSample>(src + static_cast<size_t>(8 * j) * kBytesPerSample, rows);
      for (unsigned l = 0; l < kBytesPerSample; ++l) x[l][j] = transpose8x8(rows[l]);
    }
    for (unsigned l = 0; l < kBytesPerSample; ++l) transposeBytes8x8(x[l]);
    for (uint32_t c = 0; c < job.num_channels; ++c) {
      store8(out[c] + s * 8, x[c / 8][c % 8]);
    }
  }
}

inline void scalarStepsGeneric(const CopyJob& job, uint32_t src_index, uint32_t dst_bit,
                               size_t steps) {
  const size_t bytes_per_sample = (job.num_channels + 7) / 8;
  for (uint32_t first = 0; first < job.num_channels; first += 8) {
    const uint32_t lane = first / 8;
    const uint32_t take = std::min<uint32_t>(8, job.num_channels - first);
    std::array<uint8_t*, 8> out{};
    for (uint32_t c = 0; c < take; ++c) {
      out[c] = job.dst->channel(first + c).data() + dst_bit / 8;
    }
    const uint8_t* src =
        job.bytes.data() + static_cast<size_t>(src_index) * bytes_per_sample + lane;
    for (size_t s = 0; s < steps; ++s, src += 64 * bytes_per_sample) {
      std::array<uint64_t, 8> x;
      for (unsigned j = 0; j < 8; ++j) {
        x[j] = transpose8x8(gatherRows(src + static_cast<size_t>(8 * j) * bytes_per_sample,
                                       bytes_per_sample));
      }
      transposeBytes8x8(x);
      for (uint32_t c = 0; c < take; ++c) store8(out[c] + s * 8, x[c]);
    }
  }
}

inline void scalarGroupSampleMajor(const CopyJob& job, uint32_t src_index, uint32_t dst_bit,
                                   uint32_t count) {
  const size_t bytes_per_sample = (job.num_channels + 7) / 8;
  const size_t groups = count / 8;
  constexpr size_t kBlockGroups = 64;
  std::array<uint8_t, 8 * kBlockGroups> tile;
  for (uint32_t first = 0; first < job.num_channels; first += 8) {
    const uint32_t lane = first / 8;
    const uint32_t take = std::min<uint32_t>(8, job.num_channels - first);
    std::array<uint8_t*, 8> out{};
    for (uint32_t c = 0; c < take; ++c) {
      out[c] = job.dst->channel(first + c).data() + dst_bit / 8;
    }
    const uint8_t* src = job.bytes.data() + static_cast<size_t>(src_index) * bytes_per_sample + lane;
    for (size_t base = 0; base < groups; base += kBlockGroups) {
      const size_t n = std::min(kBlockGroups, groups - base);
      for (size_t g = 0; g < n; ++g, src += 8 * bytes_per_sample) {
        uint64_t x = 0;
        if constexpr (std::endian::native == std::endian::little) {
          if (bytes_per_sample == 1) {
            std::memcpy(&x, src, 8);
          } else {
            x = gatherRows(src, bytes_per_sample);
          }
        } else {
          x = gatherRows(src, bytes_per_sample);
        }
        x = transpose8x8(x);
        for (uint32_t c = 0; c < take; ++c) {
          tile[c * kBlockGroups + g] = static_cast<uint8_t>((x >> (8 * c)) & 0xFFu);
        }
      }
      for (uint32_t c = 0; c < take; ++c) {
        std::memcpy(out[c] + base, &tile[c * kBlockGroups], n);
      }
    }
  }
}
inline void scalarSampleMajor(const CopyJob& job, uint32_t src_index, uint32_t dst_bit,
                              uint32_t count) {
  const uint32_t bytes_per_sample = (job.num_channels + 7) / 8;
  const size_t steps = count / 64;
  if (steps > 0) {
    if (bytes_per_sample == 1) {
      scalarStepsFixed<1>(job, src_index, dst_bit, steps);
    } else if (bytes_per_sample == 2) {
      scalarStepsFixed<2>(job, src_index, dst_bit, steps);
    } else if (bytes_per_sample == 4) {
      scalarStepsFixed<4>(job, src_index, dst_bit, steps);
    } else {
      scalarStepsGeneric(job, src_index, dst_bit, steps);
    }
  }
  const uint32_t done = static_cast<uint32_t>(steps) * 64;
  if (done < count) {
    scalarGroupSampleMajor(job, src_index + done, dst_bit + done, count - done);
  }
}

#if BITOSCOPE_WINDOW_ASSEMBLER_SIMD
inline void emitLane(__m128i v, uint32_t take, uint16_t* tile, size_t pitch, size_t p) {
  v = _mm_sll_epi16(v, _mm_cvtsi32_si128(static_cast<int>(8 - take)));
  for (uint32_t k = 0; k < take; ++k) {
    const uint16_t out = static_cast<uint16_t>(_mm_movemask_epi8(v));
    tile[static_cast<size_t>(take - 1 - k) * pitch + p] = out;
    v = _mm_slli_epi16(v, 1);
  }
}

constexpr std::array<int8_t, 48> laneOfThree(size_t lane) {
  std::array<int8_t, 48> from{};
  from.fill(-1);
  for (size_t row = 0; row < 16; ++row) {
    const size_t byte = 3 * row + lane;
    from[byte / 16 * 16 + row] = static_cast<int8_t>(byte % 16);
  }
  return from;
}
alignas(16) constexpr std::array<std::array<int8_t, 48>, 3> kLanesOfThree{laneOfThree(0), laneOfThree(1),
                                                                         laneOfThree(2)};

template <unsigned kBytesPerSample>
inline void sseSampleMajor(const CopyJob& job, uint32_t src_index, uint32_t dst_bit,
                     size_t pairs) {
  static_assert(kBytesPerSample >= 1 && kBytesPerSample <= 4);
  constexpr size_t kTileBytes = 8192;
  alignas(16) std::array<uint16_t, kTileBytes / 2> tile;
  const size_t block_pairs = std::max<size_t>(1, kTileBytes / (2 * job.num_channels));
  const size_t pitch = block_pairs;

  const uint8_t* src = job.bytes.data() + static_cast<size_t>(src_index) * kBytesPerSample;
  for (size_t base = 0; base < pairs; base += block_pairs) {
    const size_t n = std::min(block_pairs, pairs - base);
    for (size_t p = 0; p < n; ++p, src += 16 * kBytesPerSample) {
      if constexpr (kBytesPerSample == 1) {
        emitLane(_mm_loadu_si128(reinterpret_cast<const __m128i*>(src)),
                 job.num_channels, tile.data(), pitch, p);
      } else if constexpr (kBytesPerSample == 2) {
        const __m128i low = _mm_set1_epi16(0x00FF);
        const __m128i a = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src));
        const __m128i b = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + 16));
        emitLane(_mm_packus_epi16(_mm_and_si128(a, low), _mm_and_si128(b, low)), 8,
                 tile.data(), pitch, p);
        emitLane(_mm_packus_epi16(_mm_srli_epi16(a, 8), _mm_srli_epi16(b, 8)),
                 job.num_channels - 8, tile.data() + 8 * pitch, pitch, p);
      } else if constexpr (kBytesPerSample == 3) {
        const auto load = [](const void* from) { return _mm_loadu_si128(static_cast<const __m128i*>(from)); };
        const __m128i a = load(src);
        const __m128i b = load(src + 16);
        const __m128i c = load(src + 32);
        for (uint32_t l = 0; l < 3; ++l) {
          const int8_t* from = kLanesOfThree[l].data();
          const __m128i v = _mm_or_si128(_mm_or_si128(_mm_shuffle_epi8(a, load(from)), _mm_shuffle_epi8(b, load(from + 16))),
                                         _mm_shuffle_epi8(c, load(from + 32)));
          emitLane(v, std::min<uint32_t>(8, job.num_channels - 8 * l),
                   tile.data() + static_cast<size_t>(l) * 8 * pitch, pitch, p);
        }
      } else {
        const __m128i low = _mm_set1_epi32(0x000000FF);
        const __m128i a = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src));
        const __m128i b = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + 16));
        const __m128i c = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + 32));
        const __m128i d = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + 48));
        for (uint32_t l = 0; l < 4; ++l) {
          const uint32_t take = std::min<uint32_t>(8, job.num_channels - 8 * l);
          if (take == 0) break;
          const int shift = static_cast<int>(8 * l);
          const __m128i pa = _mm_and_si128(_mm_srli_epi32(a, shift), low);
          const __m128i pb = _mm_and_si128(_mm_srli_epi32(b, shift), low);
          const __m128i pc = _mm_and_si128(_mm_srli_epi32(c, shift), low);
          const __m128i pd = _mm_and_si128(_mm_srli_epi32(d, shift), low);
          const __m128i v =
              _mm_packus_epi16(_mm_packs_epi32(pa, pb), _mm_packs_epi32(pc, pd));
          emitLane(v, take, tile.data() + static_cast<size_t>(l) * 8 * pitch,
                   pitch, p);
        }
      }
    }
    for (uint32_t ch = 0; ch < job.num_channels; ++ch) {
      std::memcpy(job.dst->channel(ch).data() + dst_bit / 8 + base * 2,
                  tile.data() + static_cast<size_t>(ch) * pitch, n * 2);
    }
  }
}
#endif
#if !BITOSCOPE_WINDOW_ASSEMBLER_SIMD
inline uint64_t load8(const uint8_t* src) {
  uint64_t v = 0;
  if constexpr (std::endian::native == std::endian::little) {
    std::memcpy(&v, src, 8);
  } else {
    for (unsigned k = 0; k < 8; ++k) v |= static_cast<uint64_t>(src[k]) << (8 * k);
  }
  return v;
}
#endif

inline void channelMajorBytes(const uint8_t* src, uint32_t n, uint32_t first, uint32_t take,
                              uint8_t* stage, size_t pitch, size_t from, size_t to) {
  for (uint32_t j = 0; j < take; ++j) {
    uint8_t* out = stage + j * pitch;
    const uint8_t* s = src + first + j;
    for (size_t b = from; b < to; ++b) out[b] = s[b * n];
  }
}

inline size_t safeRows(const uint8_t* src, const uint8_t* end, uint32_t n, uint32_t first,
                       size_t len, size_t block) {
  const size_t avail = static_cast<size_t>(end - src);
  const size_t need = size_t{first} + 8;
  const size_t rows = avail < need ? 0 : (avail - need) / n + 1;
  return (std::min)(len, rows) / block * block;
}

#if !BITOSCOPE_WINDOW_ASSEMBLER_SIMD
inline void scalarLane8(const uint8_t* src, uint32_t n, uint32_t first, uint8_t* stage,
                        size_t pitch, size_t rows) {
  constexpr uint64_t k32 = 0x00000000FFFFFFFFull;
  constexpr uint64_t k16 = 0x0000FFFF0000FFFFull;
  constexpr uint64_t k8 = 0x00FF00FF00FF00FFull;
  for (size_t b = 0; b < rows; b += 8) {
    const uint8_t* s = src + b * n + first;
    uint64_t x0 = load8(s);
    uint64_t x1 = load8(s + size_t{n});
    uint64_t x2 = load8(s + 2 * size_t{n});
    uint64_t x3 = load8(s + 3 * size_t{n});
    uint64_t x4 = load8(s + 4 * size_t{n});
    uint64_t x5 = load8(s + 5 * size_t{n});
    uint64_t x6 = load8(s + 6 * size_t{n});
    uint64_t x7 = load8(s + 7 * size_t{n});
    swapBlocks(x0, x4, 32, k32);
    swapBlocks(x1, x5, 32, k32);
    swapBlocks(x2, x6, 32, k32);
    swapBlocks(x3, x7, 32, k32);
    swapBlocks(x0, x2, 16, k16);
    swapBlocks(x1, x3, 16, k16);
    swapBlocks(x4, x6, 16, k16);
    swapBlocks(x5, x7, 16, k16);
    swapBlocks(x0, x1, 8, k8);
    swapBlocks(x2, x3, 8, k8);
    swapBlocks(x4, x5, 8, k8);
    swapBlocks(x6, x7, 8, k8);
    store8(stage + b, x0);
    store8(stage + pitch + b, x1);
    store8(stage + 2 * pitch + b, x2);
    store8(stage + 3 * pitch + b, x3);
    store8(stage + 4 * pitch + b, x4);
    store8(stage + 5 * pitch + b, x5);
    store8(stage + 6 * pitch + b, x6);
    store8(stage + 7 * pitch + b, x7);
  }
}
#endif

#if BITOSCOPE_WINDOW_ASSEMBLER_SIMD
struct Xmm8 {
  __m128i reg[8];
  __m128i& operator[](size_t i) { return reg[i]; }
};

inline void finishTranspose8(Xmm8& y) {
  Xmm8 b;
  for (unsigned q = 0; q < 4; ++q) {
    b[q] = _mm_unpacklo_epi16(y[2 * q], y[2 * q + 1]);
    b[4 + q] = _mm_unpackhi_epi16(y[2 * q], y[2 * q + 1]);
  }
  Xmm8 a;
  for (unsigned h = 0; h < 2; ++h) {
    for (unsigned r = 0; r < 2; ++r) {
      a[4 * h + r] = _mm_unpacklo_epi32(b[4 * h + 2 * r], b[4 * h + 2 * r + 1]);
      a[4 * h + 2 + r] = _mm_unpackhi_epi32(b[4 * h + 2 * r], b[4 * h + 2 * r + 1]);
    }
  }
  for (unsigned m = 0; m < 4; ++m) {
    y[2 * m] = _mm_unpacklo_epi64(a[2 * m], a[2 * m + 1]);
    y[2 * m + 1] = _mm_unpackhi_epi64(a[2 * m], a[2 * m + 1]);
  }
}

inline void sseLane8(const uint8_t* src, uint32_t n, uint32_t first, uint32_t take,
                     uint8_t* stage, size_t pitch, size_t rows) {
  for (size_t b = 0; b < rows; b += 16) {
    const uint8_t* s = src + b * n + first;
    Xmm8 y;
    for (unsigned p = 0; p < 8; ++p) {
      y[p] = _mm_unpacklo_epi8(
          _mm_loadl_epi64(reinterpret_cast<const __m128i*>(s + (2 * p) * size_t{n})),
          _mm_loadl_epi64(reinterpret_cast<const __m128i*>(s + (2 * p + 1) * size_t{n})));
    }
    finishTranspose8(y);
    for (uint32_t j = 0; j < take; ++j) {
      _mm_storeu_si128(reinterpret_cast<__m128i*>(stage + j * pitch + b), y[j]);
    }
  }
}

template <uint32_t kChannels>
inline void sseNarrow(const uint8_t* src, uint8_t* stage, size_t pitch, size_t rows) {
  static_assert(kChannels == 2 || kChannels == 4);
  for (size_t b = 0; b < rows; b += 16) {
    const uint8_t* s = src + b * kChannels;
    const __m128i a = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s));
    const __m128i c = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s + 16));
    if constexpr (kChannels == 2) {
      const __m128i low = _mm_set1_epi16(0x00FF);
      _mm_storeu_si128(reinterpret_cast<__m128i*>(stage + b),
                       _mm_packus_epi16(_mm_and_si128(a, low), _mm_and_si128(c, low)));
      _mm_storeu_si128(reinterpret_cast<__m128i*>(stage + pitch + b),
                       _mm_packus_epi16(_mm_srli_epi16(a, 8), _mm_srli_epi16(c, 8)));
    } else {
      const __m128i d = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s + 32));
      const __m128i e = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s + 48));
      const __m128i low = _mm_set1_epi32(0x000000FF);
      for (uint32_t j = 0; j < 4; ++j) {
        const __m128i shift = _mm_cvtsi32_si128(static_cast<int>(8 * j));
        const __m128i pa = _mm_and_si128(_mm_srl_epi32(a, shift), low);
        const __m128i pc = _mm_and_si128(_mm_srl_epi32(c, shift), low);
        const __m128i pd = _mm_and_si128(_mm_srl_epi32(d, shift), low);
        const __m128i pe = _mm_and_si128(_mm_srl_epi32(e, shift), low);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(stage + j * pitch + b),
                         _mm_packus_epi16(_mm_packs_epi32(pa, pc), _mm_packs_epi32(pd, pe)));
      }
    }
  }
}

inline void sseLane16(const uint8_t* src, uint32_t n, uint32_t first, uint8_t* stage,
                      size_t pitch, size_t rows) {
  for (size_t b = 0; b < rows; b += 16) {
    const uint8_t* s = src + b * n + first;
    Xmm8 lo;
    Xmm8 hi;
    for (unsigned p = 0; p < 8; ++p) {
      const __m128i r0 =
          _mm_loadu_si128(reinterpret_cast<const __m128i*>(s + (2 * p) * size_t{n}));
      const __m128i r1 =
          _mm_loadu_si128(reinterpret_cast<const __m128i*>(s + (2 * p + 1) * size_t{n}));
      lo[p] = _mm_unpacklo_epi8(r0, r1);
      hi[p] = _mm_unpackhi_epi8(r0, r1);
    }
    finishTranspose8(lo);
    finishTranspose8(hi);
    for (uint32_t j = 0; j < 8; ++j) {
      _mm_storeu_si128(reinterpret_cast<__m128i*>(stage + j * pitch + b), lo[j]);
      _mm_storeu_si128(reinterpret_cast<__m128i*>(stage + (8 + j) * pitch + b), hi[j]);
    }
  }
}
#endif

}

BITOSCOPE_FASTER_WHEN_NOT_INLINED
void channelMajorTile(const CopyJob& job, const uint8_t* src, const uint8_t* end, size_t dst_byte,
                      size_t len, uint8_t* stage, size_t pitch) {
  const uint32_t n = job.num_channels;
  const auto copyOut = [&](uint32_t first, uint32_t take) {
    for (uint32_t j = 0; j < take; ++j) {
      std::memcpy(job.dst->channel(first + j).data() + dst_byte, stage + j * pitch, len);
    }
  };
  uint32_t first = 0;

#if BITOSCOPE_WINDOW_ASSEMBLER_SIMD
  if (n == 2 || n == 4) {
    const size_t fast = len / 16 * 16;
    if (n == 2) {
      sseNarrow<2>(src, stage, pitch, fast);
    } else {
      sseNarrow<4>(src, stage, pitch, fast);
    }
    channelMajorBytes(src, n, 0, n, stage, pitch, fast, len);
    copyOut(0, n);
    return;
  }
  for (; n - first >= 16; first += 16) {
    const size_t fast = len / 16 * 16;
    sseLane16(src, n, first, stage, pitch, fast);
    channelMajorBytes(src, n, first, 16, stage, pitch, fast, len);
    copyOut(first, 16);
  }
  constexpr size_t kBlock = 16;
#else
  constexpr size_t kBlock = 8;
#endif

  for (; first < n; first += 8) {
    const uint32_t take = (std::min)(8u, n - first);
    size_t fast = safeRows(src, end, n, first, len, kBlock);

#if BITOSCOPE_WINDOW_ASSEMBLER_SIMD
    sseLane8(src, n, first, take, stage, pitch, fast);
#else
    fast = take == 8 ? fast : 0;
    scalarLane8(src, n, first, stage, pitch, fast);
#endif

    channelMajorBytes(src, n, first, take, stage, pitch, fast, len);
    copyOut(first, take);
  }
}

void alignedChannelMajor(const CopyJob& job, uint32_t src_index, uint32_t dst_bit,
                                uint32_t count) {
  const uint32_t n = job.num_channels;
  const size_t num_bytes = count / 8;
  const size_t dst_byte = dst_bit / 8;
  const uint8_t* src = job.bytes.data() + static_cast<size_t>(src_index / 8) * n;
  if (n == 1) {
    std::memcpy(job.dst->channel(0).data() + dst_byte, src, num_bytes);
    return;
  }
  const uint8_t* end = job.bytes.data() + job.bytes.size();
  const size_t tile = channelMajorTileBytes(n);
  static_assert(8 * channelMajorTileBytes(2) <= kChannelMajorStage);
  static_assert(16 * channelMajorTileBytes(16) <= kChannelMajorStage);
  alignas(64) std::array<uint8_t, kChannelMajorStage> stage;
  for (size_t t = 0; t < num_bytes; t += tile) {
    channelMajorTile(job, src + t * n, end, dst_byte + t, (std::min)(tile, num_bytes - t),
                     stage.data(), tile);
  }
}
void alignedSampleMajor(const CopyJob& job, uint32_t src_index, uint32_t dst_bit,
                         uint32_t count) {
  uint32_t consumed = 0;

#if BITOSCOPE_WINDOW_ASSEMBLER_SIMD
  const uint32_t bytes_per_sample = (job.num_channels + 7) / 8;
  if (count >= 16 && bytes_per_sample <= 4) {
    const size_t pairs = count / 16;
    consumed = static_cast<uint32_t>(pairs) * 16;
    if (bytes_per_sample == 1) {
      sseSampleMajor<1>(job, src_index, dst_bit, pairs);
    } else if (bytes_per_sample == 2) {
      sseSampleMajor<2>(job, src_index, dst_bit, pairs);
    } else if (bytes_per_sample == 3) {
      sseSampleMajor<3>(job, src_index, dst_bit, pairs);
    } else {
      sseSampleMajor<4>(job, src_index, dst_bit, pairs);
    }
  }
#endif

  if (consumed < count) {
    scalarSampleMajor(job, src_index + consumed, dst_bit + consumed, count - consumed);
  }
}

}
