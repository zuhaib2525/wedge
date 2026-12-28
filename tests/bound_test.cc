#include "wedge/bound.h"

#include <gtest/gtest.h>

#include <cmath>
#include <random>

namespace wedge {
namespace {

constexpr VariableSet A = 1, B = 2, C = 4, D = 8;

TEST(AgmBound, KnownShapes) {
  const double n = 1000;
  EXPECT_NEAR(agm_bound(A | B | C, {{A | B, n}, {B | C, n}, {A | C, n}}), std::pow(n, 1.5), 1e-3);
  EXPECT_NEAR(agm_bound(A | B | C | D, {{A | B, n}, {B | C, n}, {C | D, n}, {A | D, n}}), n * n,
              1e-3);
  EXPECT_NEAR(agm_bound(A | B | C, {{A | B, n}, {B | C, n}}), n * n, 1e-3);
  EXPECT_NEAR(agm_bound(A | B | C | D,
                        {{A | B, n}, {A | C, n}, {A | D, n}, {B | C, n}, {B | D, n}, {C | D, n}}),
              n * n, 1e-3);
}

TEST(AgmBound, UsesUnequalSizes) {
  // Covering the triangle with the two small edges is cheaper than halves of all three.
  EXPECT_NEAR(agm_bound(A | B | C, {{A | B, 10}, {B | C, 10}, {A | C, 1e6}}), 100, 1e-6);
  EXPECT_NEAR(agm_bound(A | B | C, {{A | B, 4}, {B | C, 9}, {A | C, 16}}), std::sqrt(4.0 * 9 * 16),
              1e-9);
}

TEST(AgmBound, DegenerateInputs) {
  EXPECT_EQ(agm_bound(0, {}), 1.0);
  EXPECT_EQ(agm_bound(A, {{A, 0}}), 0.0);
  EXPECT_EQ(agm_bound(A | B, {{A | B, 1}}), 1.0);
  EXPECT_THROW(agm_bound(A | B, {{A, 5}}), std::invalid_argument);
}

// Any fractional edge cover is an upper bound on the optimum, so no sampled one
// may beat the solver; the packing it returns is optimal by duality.
TEST(AgmBound, NeverExceedsASampledCover) {
  std::mt19937 rng(7);
  std::uniform_real_distribution<double> weight(0.0, 1.0);
  for (int round = 0; round < 300; ++round) {
    const int variables = 2 + static_cast<int>(rng() % 5);
    const VariableSet all = (VariableSet{1} << variables) - 1;
    std::vector<Edge> edges;
    for (int v = 0; v < variables; ++v) {
      const VariableSet other = VariableSet{1} << rng() % static_cast<unsigned>(variables);
      edges.push_back({VariableSet{1} << v | other, 1.0 + rng() % 1000});
    }
    const double bound = agm_bound(all, edges);
    for (int sample = 0; sample < 50; ++sample) {
      std::vector<double> cover(edges.size());
      for (double& w : cover) w = weight(rng);
      double scale = 1.0;
      for (int v = 0; v < variables; ++v) {
        double covered = 0.0;
        for (std::size_t e = 0; e < edges.size(); ++e) {
          if (edges[e].variables >> v & 1) covered += cover[e];
        }
        scale = std::max(scale, 1.0 / covered);
      }
      double log_size = 0.0;
      for (std::size_t e = 0; e < edges.size(); ++e) {
        log_size += scale * cover[e] * std::log2(edges[e].size);
      }
      ASSERT_LE(std::log2(bound), log_size + 1e-6);
    }
  }
}

}  // namespace
}  // namespace wedge
