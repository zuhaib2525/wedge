#include "wedge/intersect.h"

#include <algorithm>
#include <array>
#include <bit>
#include <utility>

#if defined(__SSE4_1__)
#include <smmintrin.h>
#define WEDGE_HAVE_VECTOR 1
#elif defined(__ARM_NEON) && defined(__aarch64__)
#include <arm_neon.h>
#define WEDGE_HAVE_VECTOR 1
#endif

namespace wedge {
namespace {

// Above this size ratio, search the larger side instead of scanning it. In
// isolation the vector kernel stays ahead until about 128 (bench/kernels.cc), but
// whole queries run equally fast anywhere from 16 to 128, and a lower ratio
// keeps the cost of an intersection closer to the size of its smaller side.
constexpr std::size_t kGallopRatio = 64;

template <bool kStore>
std::size_t merge_from(CodeSpan a, std::size_t i, CodeSpan b, std::size_t j, Code* out,
                       std::size_t count) {
  while (i < a.size() && j < b.size()) {
    const Code x = a[i];
    const Code y = b[j];
    if constexpr (kStore) out[count] = x;
    count += x == y;
    i += x <= y;
    j += y <= x;
  }
  return count;
}

template <bool kStore>
std::size_t galloping_impl(CodeSpan small, CodeSpan large, Code* out) {
  std::size_t count = 0;
  std::size_t j = 0;
  for (const Code x : small) {
    j = gallop(large, j, x);
    if (j == large.size()) break;
    if (large[j] != x) continue;
    if constexpr (kStore) out[count] = x;
    ++count;
  }
  return count;
}

#if defined(WEDGE_HAVE_VECTOR)

// kCompact[mask] is a byte shuffle that moves the lanes set in `mask` to the front.
constexpr auto kCompact = [] {
  std::array<std::array<std::uint8_t, 16>, 16> table{};
  for (std::size_t mask = 0; mask < 16; ++mask) {
    std::size_t to = 0;
    for (std::size_t lane = 0; lane < 4; ++lane) {
      if ((mask >> lane & 1) == 0) continue;
      for (std::size_t byte = 0; byte < 4; ++byte) {
        table[mask][to * 4 + byte] = static_cast<std::uint8_t>(lane * 4 + byte);
      }
      ++to;
    }
  }
  return table;
}();

#if defined(__SSE4_1__)

using Block = __m128i;

Block load(const Code* p) { return _mm_loadu_si128(reinterpret_cast<const __m128i*>(p)); }

// Bit i is set when lane i of `a` equals any lane of `b`.
unsigned match_mask(Block a, Block b) {
  const Block r0 = _mm_cmpeq_epi32(a, b);
  const Block r1 = _mm_cmpeq_epi32(a, _mm_shuffle_epi32(b, _MM_SHUFFLE(0, 3, 2, 1)));
  const Block r2 = _mm_cmpeq_epi32(a, _mm_shuffle_epi32(b, _MM_SHUFFLE(1, 0, 3, 2)));
  const Block r3 = _mm_cmpeq_epi32(a, _mm_shuffle_epi32(b, _MM_SHUFFLE(2, 1, 0, 3)));
  const Block any = _mm_or_si128(_mm_or_si128(r0, r1), _mm_or_si128(r2, r3));
  return static_cast<unsigned>(_mm_movemask_ps(_mm_castsi128_ps(any)));
}

void store_matches(Block a, unsigned mask, Code* out) {
  const Block order = _mm_loadu_si128(reinterpret_cast<const __m128i*>(kCompact[mask].data()));
  _mm_storeu_si128(reinterpret_cast<__m128i*>(out), _mm_shuffle_epi8(a, order));
}

#else

using Block = uint32x4_t;

Block load(const Code* p) { return vld1q_u32(p); }

unsigned match_mask(Block a, Block b) {
  const uint32x4_t r0 = vceqq_u32(a, b);
  const uint32x4_t r1 = vceqq_u32(a, vextq_u32(b, b, 1));
  const uint32x4_t r2 = vceqq_u32(a, vextq_u32(b, b, 2));
  const uint32x4_t r3 = vceqq_u32(a, vextq_u32(b, b, 3));
  const uint32x4_t any = vorrq_u32(vorrq_u32(r0, r1), vorrq_u32(r2, r3));
  constexpr std::uint32_t kLaneBit[4] = {1, 2, 4, 8};
  return vaddvq_u32(vandq_u32(any, vld1q_u32(kLaneBit)));
}

void store_matches(Block a, unsigned mask, Code* out) {
  const uint8x16_t order = vld1q_u8(kCompact[mask].data());
  vst1q_u32(out, vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(a), order)));
}

#endif

// Compares blocks of four all-against-all, then advances whichever block ends
// first. A value matches at most once because both inputs are duplicate-free.
template <bool kStore>
std::size_t vector_impl(CodeSpan a, CodeSpan b, Code* out) {
  std::size_t i = 0;
  std::size_t j = 0;
  std::size_t count = 0;
  const std::size_t a_blocks = a.size() & ~std::size_t{3};
  const std::size_t b_blocks = b.size() & ~std::size_t{3};
  while (i < a_blocks && j < b_blocks) {
    const Block block = load(a.data() + i);
    const unsigned mask = match_mask(block, load(b.data() + j));
    if constexpr (kStore) store_matches(block, mask, out + count);
    count += static_cast<std::size_t>(std::popcount(mask));
    const Code a_last = a[i + 3];
    const Code b_last = b[j + 3];
    i += a_last <= b_last ? 4 : 0;
    j += b_last <= a_last ? 4 : 0;
  }
  return merge_from<kStore>(a, i, b, j, out, count);
}

#endif

template <bool kStore>
std::size_t dispatch(CodeSpan a, CodeSpan b, Code* out) {
  if (a.size() > b.size()) std::swap(a, b);
  if (a.empty() || a.back() < b.front() || b.back() < a.front()) return 0;
  if (b.size() / a.size() >= kGallopRatio) return galloping_impl<kStore>(a, b, out);
#if defined(WEDGE_HAVE_VECTOR)
  return vector_impl<kStore>(a, b, out);
#else
  return merge_from<kStore>(a, 0, b, 0, out, 0);
#endif
}

}  // namespace

std::size_t gallop(CodeSpan values, std::size_t from, Code target) {
  if (from >= values.size() || values[from] >= target) return from;
  std::size_t step = 1;
  std::size_t below = from;
  while (step < values.size() - below && values[below + step] < target) {
    below += step;
    step *= 2;
  }
  const auto first = values.begin() + static_cast<std::ptrdiff_t>(below + 1);
  const auto last =
      values.begin() + static_cast<std::ptrdiff_t>(std::min(below + step, values.size()));
  return static_cast<std::size_t>(std::lower_bound(first, last, target) - values.begin());
}

std::size_t intersect(CodeSpan a, CodeSpan b, Code* out) { return dispatch<true>(a, b, out); }
std::size_t intersect_count(CodeSpan a, CodeSpan b) { return dispatch<false>(a, b, nullptr); }

namespace kernel {

std::size_t merge(CodeSpan a, CodeSpan b, Code* out) {
  return merge_from<true>(a, 0, b, 0, out, 0);
}
std::size_t merge_count(CodeSpan a, CodeSpan b) {
  return merge_from<false>(a, 0, b, 0, nullptr, 0);
}
std::size_t galloping(CodeSpan small, CodeSpan large, Code* out) {
  return galloping_impl<true>(small, large, out);
}
std::size_t galloping_count(CodeSpan small, CodeSpan large) {
  return galloping_impl<false>(small, large, nullptr);
}

#if defined(WEDGE_HAVE_VECTOR)
std::size_t vector(CodeSpan a, CodeSpan b, Code* out) { return vector_impl<true>(a, b, out); }
std::size_t vector_count(CodeSpan a, CodeSpan b) { return vector_impl<false>(a, b, nullptr); }
#else
std::size_t vector(CodeSpan a, CodeSpan b, Code* out) { return merge(a, b, out); }
std::size_t vector_count(CodeSpan a, CodeSpan b) { return merge_count(a, b); }
#endif

}  // namespace kernel
}  // namespace wedge
