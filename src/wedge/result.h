#pragma once

#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

#include "wedge/types.h"

namespace wedge {

struct ExecutionOptions {
  unsigned threads = 1;
  bool count_only = true;
};

struct ExecutionResult {
  std::uint64_t count = 0;
  // Candidate values examined by the multiway join, or tuples produced by all
  // steps of the hash join. Unlike time, this does not depend on the machine.
  std::uint64_t work = 0;
  std::vector<Codes> rows;  // row-major over the query head, one chunk per worker
};

// Counts are exact or an error; a silently wrapped count is worse than none.
// Overflow is recorded by sticking at the maximum instead of throwing at once,
// because a factor of zero further on still makes the exact answer zero.
inline constexpr std::uint64_t kTooMany = std::numeric_limits<std::uint64_t>::max();

inline std::uint64_t saturating_add(std::uint64_t a, std::uint64_t b) {
  std::uint64_t sum = 0;
  return __builtin_add_overflow(a, b, &sum) ? kTooMany : sum;
}

inline std::uint64_t saturating_multiply(std::uint64_t a, std::uint64_t b) {
  std::uint64_t product = 0;
  return __builtin_mul_overflow(a, b, &product) ? kTooMany : product;
}

inline void require_exact(std::uint64_t count) {
  if (count == kTooMany) throw std::overflow_error("the result has 2^64 - 1 rows or more");
}

}  // namespace wedge
