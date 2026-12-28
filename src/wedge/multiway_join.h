#pragma once

#include <memory>
#include <vector>

#include "wedge/atoms.h"
#include "wedge/planner.h"
#include "wedge/result.h"
#include "wedge/trie.h"

namespace wedge {

// A worst-case optimal join (Generic Join over sorted tries). Binds one variable
// at a time by intersecting the values that every relevant relation allows.
class MultiwayJoin {
 public:
  // Builds the tries, in parallel when there are several.
  MultiwayJoin(const BoundQuery& bound, const MultiwayPlan& plan, std::size_t domain_size,
               unsigned threads);

  ExecutionResult run(const ExecutionOptions& options) const;

 private:
  class Worker;
  struct Task;

  struct Operand {
    std::uint32_t atom;
    std::uint32_t level;
    // Whether the matching trie entry is needed, not just the fact that it
    // exists: either to descend further or to read how often the row occurs.
    bool needs_entry;
    bool is_last_level;
  };

  struct Step {
    int variable = -1;
    std::vector<Operand> first_level;  // first trie level, found by direct lookup
    std::vector<Operand> deeper;       // later levels, found by intersection
    std::vector<int> smaller;          // earlier variables that must be less than this one
    std::vector<int> larger;
    std::vector<int> children;
    bool only_membership = false;  // no operand needs its entry
  };

  std::uint64_t run_tree(int root, const ExecutionOptions& options, ExecutionResult& result) const;
  CodeSpan root_candidates(const Step& step) const;

  const BoundQuery& bound_;
  std::vector<Step> steps_;
  std::vector<int> roots_;
  std::vector<std::shared_ptr<const Trie>> tries_;  // per atom; equal ones are shared
};

}  // namespace wedge
