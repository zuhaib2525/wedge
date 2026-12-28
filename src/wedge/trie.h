#pragma once

#include <cstdint>
#include <vector>

#include "wedge/types.h"

namespace wedge {

struct Range {
  std::uint32_t begin = 0;
  std::uint32_t end = 0;
  std::uint32_t size() const { return end - begin; }
  bool empty() const { return begin == end; }
};

// A relation sorted by its columns in order, with shared prefixes stored once.
// Level k holds the k-th column; the children of entry p at level k are the
// entries [child[p], child[p + 1]) at level k + 1.
class Trie {
 public:
  // The columns must have equal length and hold codes below `domain_size`.
  Trie(const std::vector<CodeSpan>& columns, std::size_t domain_size);

  std::size_t depth() const { return levels_.size(); }
  std::size_t tuples() const { return levels_.back().keys.size(); }
  CodeSpan keys(std::size_t level) const { return levels_[level].keys; }
  CodeSpan keys(std::size_t level, Range r) const { return keys(level).subspan(r.begin, r.size()); }
  Range children(std::size_t level, std::uint32_t entry) const {
    const auto& child = levels_[level].child;
    return {child[entry], child[entry + 1]};
  }

  // Index of `code` at the first level, or kAbsent.
  std::uint32_t find_root(Code code) const { return root_index_[code]; }
  static constexpr std::uint32_t kAbsent = ~std::uint32_t{0};

  // Tables are bags. Rows that occur more than once are stored once with a
  // count; the counts are omitted when every row is unique.
  bool has_duplicates() const { return !multiplicity_.empty(); }
  std::uint32_t multiplicity(std::uint32_t entry) const { return multiplicity_[entry]; }

 private:
  struct Level {
    Codes keys;
    std::vector<std::uint32_t> child;
  };
  std::vector<Level> levels_;
  std::vector<std::uint32_t> root_index_;
  std::vector<std::uint32_t> multiplicity_;
};

}  // namespace wedge
