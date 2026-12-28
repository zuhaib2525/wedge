#pragma once

#include <cstdint>
#include <vector>

namespace wedge {

using VariableSet = std::uint32_t;  // bit v is variable v

struct Edge {
  VariableSet variables;
  double size;  // number of distinct tuples over `variables`
};

// The Atserias-Grohe-Marx bound: the largest number of distinct assignments to
// `variables` that relations of these sizes can produce. Every variable must be
// covered by some edge. Edges may mention variables outside the set, in which
// case `size` must already be the size of the projection.
double agm_bound(VariableSet variables, const std::vector<Edge>& edges);

}  // namespace wedge
