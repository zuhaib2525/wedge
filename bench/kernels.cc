// Cost of each intersection kernel as the two lists grow apart in size. This is
// the measurement behind kGallopRatio in src/wedge/intersect.cc.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <random>
#include <vector>

#include "wedge/intersect.h"

namespace {

wedge::Codes random_list(std::mt19937& rng, std::size_t size, wedge::Code limit) {
  wedge::Codes values(size * 2);
  for (wedge::Code& v : values) v = rng() % limit;
  std::sort(values.begin(), values.end());
  values.erase(std::unique(values.begin(), values.end()), values.end());
  std::shuffle(values.begin(), values.end(), rng);
  values.resize(std::min(size, values.size()));
  std::sort(values.begin(), values.end());
  return values;
}

template <typename Kernel>
double nanoseconds(const std::vector<std::pair<wedge::Codes, wedge::Codes>>& pairs, Kernel kernel) {
  double best = 1e18;
  static volatile std::size_t sink = 0;
  for (int round = 0; round < 7; ++round) {
    const auto start = std::chrono::steady_clock::now();
    std::size_t total = 0;
    for (const auto& [a, b] : pairs) total += kernel(a, b);
    const std::chrono::duration<double, std::nano> elapsed =
        std::chrono::steady_clock::now() - start;
    sink = sink + total;
    best = std::min(best, elapsed.count() / static_cast<double>(pairs.size()));
  }
  return best;
}

}  // namespace

int main() {
  constexpr std::size_t kSmall = 64;
  constexpr std::size_t kPairs = 256;  // distinct inputs, so branches cannot be memorised
  std::mt19937 rng(1);
  std::printf("ns per intersection, short list of %zu codes\n", kSmall);
  std::printf("%6s %10s %10s %10s\n", "ratio", "merge", "vector", "gallop");
  for (std::size_t ratio = 1; ratio <= 1024; ratio *= 2) {
    std::vector<std::pair<wedge::Codes, wedge::Codes>> pairs;
    const auto limit = static_cast<wedge::Code>(kSmall * ratio * 4);
    for (std::size_t i = 0; i < kPairs; ++i) {
      pairs.emplace_back(random_list(rng, kSmall, limit), random_list(rng, kSmall * ratio, limit));
    }
    std::printf("%6zu %10.0f %10.0f %10.0f\n", ratio,
                nanoseconds(pairs, wedge::kernel::merge_count),
                nanoseconds(pairs, wedge::kernel::vector_count),
                nanoseconds(pairs, wedge::kernel::galloping_count));
  }
}
