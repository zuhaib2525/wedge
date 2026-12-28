#pragma once

#include <cstddef>

#include "wedge/types.h"

namespace wedge {

// All inputs are strictly increasing.

// `out` needs room for min(a.size(), b.size()) + kIntersectSlack codes: the
// vector kernel always stores four lanes and then advances by the match count.
inline constexpr std::size_t kIntersectSlack = 4;

std::size_t intersect(CodeSpan a, CodeSpan b, Code* out);
std::size_t intersect_count(CodeSpan a, CodeSpan b);

// First index in [from, values.size()) whose value is >= target. The cost is
// logarithmic in the distance moved, not in the size of `values`.
std::size_t gallop(CodeSpan values, std::size_t from, Code target);

// The individual kernels, so that tests and benchmarks can pin one.
namespace kernel {
std::size_t merge(CodeSpan a, CodeSpan b, Code* out);
std::size_t merge_count(CodeSpan a, CodeSpan b);
std::size_t galloping(CodeSpan small, CodeSpan large, Code* out);
std::size_t galloping_count(CodeSpan small, CodeSpan large);
std::size_t vector(CodeSpan a, CodeSpan b, Code* out);
std::size_t vector_count(CodeSpan a, CodeSpan b);
}  // namespace kernel

}  // namespace wedge
