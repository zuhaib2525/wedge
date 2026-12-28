#include "wedge/trie.h"

#include <gtest/gtest.h>

#include <map>
#include <random>

namespace wedge {
namespace {

using Bag = std::map<Codes, std::uint32_t>;

void walk(const Trie& trie, std::size_t level, Range range, Codes& prefix, Bag& out) {
  for (std::uint32_t e = range.begin; e < range.end; ++e) {
    if (e > range.begin) ASSERT_LT(trie.keys(level)[e - 1], trie.keys(level)[e]);
    prefix.push_back(trie.keys(level)[e]);
    if (level + 1 == trie.depth()) {
      out[prefix] = trie.has_duplicates() ? trie.multiplicity(e) : 1;
    } else {
      ASSERT_FALSE(trie.children(level, e).empty());
      walk(trie, level + 1, trie.children(level, e), prefix, out);
    }
    prefix.pop_back();
  }
}

TEST(Trie, HoldsExactlyTheRowsItWasBuiltFrom) {
  std::mt19937 rng(11);
  for (int round = 0; round < 200; ++round) {
    const std::size_t arity = 1 + rng() % 4;
    const std::size_t rows = rng() % 200;
    const Code domain = std::vector<Code>{1, 5, 3000, 5'000'000}[rng() % 4];
    std::vector<Codes> columns(arity, Codes(rows));
    Bag expected;
    for (std::size_t r = 0; r < rows; ++r) {
      Codes row;
      for (Codes& column : columns) row.push_back(column[r] = rng() % domain);
      ++expected[row];
    }
    const Trie trie({columns.begin(), columns.end()}, domain);
    Bag actual;
    Codes prefix;
    const Range all{0, static_cast<std::uint32_t>(trie.keys(0).size())};
    walk(trie, 0, all, prefix, actual);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(trie.tuples(), expected.size());
  }
}

TEST(Trie, FindsRootsByCode) {
  const Codes column{4, 2, 4};
  const Trie trie({CodeSpan(column)}, 6);
  EXPECT_EQ(trie.find_root(2), 0U);
  EXPECT_EQ(trie.find_root(4), 1U);
  EXPECT_EQ(trie.find_root(3), Trie::kAbsent);
  EXPECT_EQ(trie.multiplicity(1), 2U);
}

}  // namespace
}  // namespace wedge
