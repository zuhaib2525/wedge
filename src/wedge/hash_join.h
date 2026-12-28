#pragma once

#include <cstdint>
#include <optional>

#include "wedge/atoms.h"
#include "wedge/planner.h"
#include "wedge/result.h"

namespace wedge {

// A pipeline of binary hash joins: scan the first relation and probe a hash
// table on each of the others in turn. Nothing is materialised between steps.
class HashJoin {
 public:
  HashJoin(const BoundQuery& bound, const HashPlan& plan);

  // Gives up and returns nothing once the steps have produced more than
  // `work_limit` tuples between them, checked every few thousand tuples.
  std::optional<ExecutionResult> run(const ExecutionOptions& options,
                                     std::uint64_t work_limit) const;

 private:
  class Worker;

  struct Step {
    std::vector<int> key;      // variables already bound by earlier steps
    std::vector<int> payload;  // variables this step binds
    std::vector<LessThan> filters;
    // Rows grouped by hash bucket; each entry is the key followed by the payload.
    std::vector<std::uint32_t> bucket_start;
    Codes entries;
  };

  const BoundQuery& bound_;
  std::vector<Step> steps_;
};

}  // namespace wedge
