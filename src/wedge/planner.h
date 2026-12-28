#pragma once

#include <string>
#include <vector>

#include "wedge/atoms.h"

namespace wedge {

// The multiway join binds one variable at a time. Once some variables are
// fixed, the rest may fall apart into groups that no longer constrain each
// other; when only a count is wanted those groups can be counted separately and
// multiplied. Each node is one variable and its children are such groups. When
// tuples are produced instead, every node has at most one child.
struct VariableNode {
  int variable = -1;
  VariableSet ancestors = 0;
  std::vector<int> children;
};

// Atoms over the same columns in the same order can share one trie.
struct TrieLayout {
  std::vector<CodeSpan> columns;
  std::vector<std::size_t> atoms;
};

struct MultiwayPlan {
  std::vector<VariableNode> nodes;  // preorder
  std::vector<int> roots;
  std::vector<TrieLayout> tries;
  double cost = 0.0;  // expected number of candidate values examined
};

struct HashPlan {
  std::vector<std::size_t> atoms;  // left-deep order; the first is scanned
  double cost = 0.0;               // expected number of tuples produced by all steps
};

MultiwayPlan plan_multiway(const BoundQuery& bound, const Estimator& estimate,
                           bool split_independent);
HashPlan plan_hash(const BoundQuery& bound, const Estimator& estimate);

// True when repeatedly removing ears (GYO reduction) leaves nothing.
bool is_acyclic(const std::vector<VariableSet>& edges);

std::string describe(const MultiwayPlan& plan, const Query& query);
std::string describe(const HashPlan& plan, const BoundQuery& bound);

}  // namespace wedge
