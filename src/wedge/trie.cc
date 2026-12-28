#include "wedge/trie.h"

#include <algorithm>
#include <array>
#include <numeric>
#include <utility>

namespace wedge {
namespace {

// Stable LSD radix sort of `order` by `key[order[i]]`.
void sort_by(CodeSpan key, std::size_t domain_size, std::vector<std::uint32_t>& order,
             std::vector<std::uint32_t>& scratch) {
  constexpr unsigned kDigitBits = 11;
  constexpr std::size_t kBuckets = std::size_t{1} << kDigitBits;
  for (unsigned shift = 0; shift < 32 && (domain_size - 1) >> shift != 0; shift += kDigitBits) {
    const auto digit = [&](std::uint32_t row) { return key[row] >> shift & (kBuckets - 1); };
    std::array<std::uint32_t, kBuckets + 1> start{};
    for (const std::uint32_t row : order) ++start[digit(row) + 1];
    std::partial_sum(start.begin(), start.end(), start.begin());
    for (const std::uint32_t row : order) scratch[start[digit(row)]++] = row;
    std::swap(order, scratch);
  }
}

}  // namespace

Trie::Trie(const std::vector<CodeSpan>& columns, std::size_t domain_size)
    : levels_(columns.size()), root_index_(domain_size, kAbsent) {
  const std::size_t rows = columns.front().size();
  const std::size_t depth = columns.size();
  for (std::size_t level = 0; level + 1 < depth; ++level) levels_[level].child.push_back(0);
  if (rows == 0) return;

  std::vector<std::uint32_t> order(rows);
  std::iota(order.begin(), order.end(), 0U);
  std::vector<std::uint32_t> scratch(rows);
  for (std::size_t c = depth; c-- > 0;) sort_by(columns[c], domain_size, order, scratch);

  bool duplicates = false;
  std::vector<std::uint32_t> counts;
  for (std::size_t i = 0; i < rows; ++i) {
    std::size_t changed = 0;  // first level at which this row differs from the previous one
    if (i > 0) {
      while (changed < depth && columns[changed][order[i]] == columns[changed][order[i - 1]]) {
        ++changed;
      }
    }
    if (changed == depth) {
      ++counts.back();
      duplicates = true;
      continue;
    }
    for (std::size_t level = changed; level < depth; ++level) {
      levels_[level].keys.push_back(columns[level][order[i]]);
      if (level + 1 < depth) levels_[level].child.push_back(0);
    }
    // Every ancestor's child range now ends after the entries just added.
    for (std::size_t level = 0; level + 1 < depth; ++level) {
      levels_[level].child.back() = static_cast<std::uint32_t>(levels_[level + 1].keys.size());
    }
    counts.push_back(1);
  }
  if (duplicates) multiplicity_ = std::move(counts);

  const Codes& roots = levels_.front().keys;
  for (std::size_t i = 0; i < roots.size(); ++i) {
    root_index_[roots[i]] = static_cast<std::uint32_t>(i);
  }
}

}  // namespace wedge
