#include "wedge/intersect.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <random>
#include <set>

namespace wedge {
namespace {

Codes random_set(std::mt19937& rng, std::size_t size, Code limit) {
  std::set<Code> values;
  while (values.size() < size) values.insert(rng() % limit);
  return {values.begin(), values.end()};
}

void check_all_kernels(const Codes& a, const Codes& b) {
  Codes expected;
  std::set_intersection(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(expected));
  using Store = std::size_t (*)(CodeSpan, CodeSpan, Code*);
  using Count = std::size_t (*)(CodeSpan, CodeSpan);
  const std::pair<Store, Count> kernels[] = {
      {intersect, intersect_count},
      {kernel::merge, kernel::merge_count},
      {kernel::galloping, kernel::galloping_count},
      {kernel::vector, kernel::vector_count},
  };
  for (const auto& [store, count] : kernels) {
    // Exactly the documented capacity, so AddressSanitizer catches any excess.
    Codes out(std::min(a.size(), b.size()) + kIntersectSlack);
    const std::size_t n = store(a, b, out.data());
    ASSERT_EQ(count(a, b), expected.size());
    ASSERT_EQ(Codes(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(n)), expected);
  }
}

TEST(Intersect, EverySmallSizeCombination) {
  std::mt19937 rng(1);
  for (std::size_t n = 0; n <= 20; ++n) {
    for (std::size_t m = 0; m <= 20; ++m) {
      for (const Code limit : {24U, 60U, 1000U}) {
        check_all_kernels(random_set(rng, n, limit), random_set(rng, m, limit));
      }
    }
  }
}

TEST(Intersect, SkewedSizes) {
  std::mt19937 rng(2);
  for (const std::size_t large : {100U, 5000U, 100000U}) {
    for (const std::size_t small : {1U, 7U, 90U}) {
      check_all_kernels(random_set(rng, small, 200000), random_set(rng, large, 200000));
      check_all_kernels(random_set(rng, large, 200000), random_set(rng, small, 200000));
    }
  }
}

TEST(Intersect, CodesWithTheHighBitSet) {
  const Codes a{0, 1, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFD, 0xFFFFFFFE};
  const Codes b{1, 2, 0x80000000, 0x80000001, 0xFFFFFFFE};
  check_all_kernels(a, b);
  check_all_kernels(a, a);
}

TEST(Gallop, MatchesLowerBoundFromAnyStart) {
  std::mt19937 rng(3);
  for (std::size_t size = 0; size < 40; ++size) {
    const Codes values = random_set(rng, size, 100);
    for (std::size_t from = 0; from <= size; ++from) {
      for (Code target = 0; target <= 101; ++target) {
        const auto expected = std::lower_bound(values.begin() + static_cast<std::ptrdiff_t>(from),
                                               values.end(), target) -
                              values.begin();
        ASSERT_EQ(gallop(values, from, target), static_cast<std::size_t>(expected));
      }
    }
  }
}

}  // namespace
}  // namespace wedge
