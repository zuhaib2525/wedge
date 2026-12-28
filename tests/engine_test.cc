#include "wedge/engine.h"

#include <gtest/gtest.h>

#include <numeric>

#include "wedge/hash_join.h"
#include "wedge/planner.h"

namespace wedge {
namespace {

Database make_database(std::size_t arity, std::vector<std::int64_t> values) {
  DatabaseBuilder builder;
  builder.add("E", arity, std::move(values));
  return builder.build();
}

// Two hubs joined to everything. Joining any two of the three edge relations
// gives about n^2 tuples, while the graph has O(n) triangles.
Database hub_graph(std::int64_t n) {
  std::vector<std::int64_t> values;
  for (std::int64_t i = 1; i <= n; ++i) values.insert(values.end(), {0, i, i, 0});
  return make_database(2, std::move(values));
}

constexpr const char* kTriangle = "Q(*) :- E(a,b), E(b,c), E(a,c).";

TEST(Engine, HubGraphNeedsLinearWork) {
  const Database db = hub_graph(2000);
  const Query triangle = parse_query(kTriangle);
  const RunReport multiway = run(triangle, db, {.strategy = Strategy::kMultiway});
  const RunReport hash = run(triangle, db, {.strategy = Strategy::kHash});
  EXPECT_EQ(multiway.result.count, 0U);
  EXPECT_EQ(hash.result.count, 0U);
  EXPECT_LT(multiway.result.work, 10 * 4000U);
  EXPECT_GT(hash.result.work, 2000U * 2000U);
}

TEST(Engine, HashJoinStopsAtItsWorkLimit) {
  const Database db = hub_graph(500);
  const Query triangle = parse_query(kTriangle);
  const BoundQuery bound = bind(triangle, db);
  const HashJoin join(bound, plan_hash(bound, Estimator(bound)));
  EXPECT_FALSE(join.run({.threads = 2}, 10'000).has_value());
  EXPECT_TRUE(join.run({.threads = 2}, 10'000'000).has_value());
}

TEST(Engine, FallsBackWhenTheHashEstimateWasTooLow) {
  // The average vertex has degree one, so walks from vertex 0 look cheap to
  // enumerate. In fact 0 is a hub and there are kHub^2 walks of length three.
  constexpr std::int64_t kHub = 1000;
  std::vector<std::int64_t> values;
  for (std::int64_t i = 1; i <= kHub; ++i) values.insert(values.end(), {0, i, i, 0});
  for (std::int64_t i = 0; i < 100'000; ++i) {
    values.insert(values.end(), {10'000 + 2 * i, 10'001 + 2 * i});
  }
  const Database db = make_database(2, std::move(values));
  const Query walks = parse_query("Q(*) :- E(0,b), E(b,c), E(c,d).");
  for (const bool count_only : {true, false}) {
    const RunReport report = run(walks, db, {.count_only = count_only});
    EXPECT_TRUE(report.abandoned_hash);
    EXPECT_TRUE(report.used_multiway);
    EXPECT_EQ(report.result.count, static_cast<std::uint64_t>(kHub * kHub));
    if (count_only) continue;
    std::size_t codes = 0;
    for (const Codes& chunk : report.result.rows) codes += chunk.size();
    EXPECT_EQ(codes, 3 * report.result.count);  // nothing left over from the abandoned attempt
  }
}

TEST(Engine, SplitsHubsBetweenThreadsWithoutLosingRows) {
  // One vertex adjacent to a long path: every triangle contains the hub.
  constexpr std::int64_t kLength = 5000;
  std::vector<std::int64_t> values;
  for (std::int64_t i = 1; i <= kLength; ++i) {
    values.insert(values.end(), {0, i});
    if (i < kLength) values.insert(values.end(), {i, i + 1});
  }
  const Database db = make_database(2, std::move(values));
  const Query triangle = parse_query(kTriangle);
  for (const bool count_only : {true, false}) {
    const RunReport report = run(
        triangle, db, {.strategy = Strategy::kMultiway, .threads = 4, .count_only = count_only});
    EXPECT_EQ(report.result.count, static_cast<std::uint64_t>(kLength - 1));
    if (count_only) continue;
    std::size_t codes = 0;
    for (const Codes& chunk : report.result.rows) codes += chunk.size();
    EXPECT_EQ(codes, 3 * report.result.count);
  }
}

TEST(Engine, CountsLargerThan64BitsAreAnError) {
  std::vector<std::int64_t> values(64);
  std::iota(values.begin(), values.end(), 0);
  const Database db = make_database(1, std::move(values));
  const auto count = [&](int variables) {
    std::string text = "Q(*) :- E(v0)";
    for (int i = 1; i < variables; ++i) text += ", E(v" + std::to_string(i) + ")";
    return run(parse_query(text), db, {.strategy = Strategy::kMultiway}).result.count;
  };
  EXPECT_EQ(count(10), std::uint64_t{1} << 60);
  EXPECT_THROW(count(11), std::overflow_error);
}

TEST(Engine, ZeroTimesAnOverflowIsZero) {
  std::vector<std::int64_t> many(128);
  std::iota(many.begin(), many.end(), 0);
  DatabaseBuilder builder;
  builder.add("E", 1, std::move(many));
  builder.add("Z", 2, {1, 2});  // no edge runs both ways, so the last group has no matches
  const Database db = builder.build();
  std::string text = "Q(*) :- E(v0)";
  for (int i = 1; i < 10; ++i) text += ", E(v" + std::to_string(i) + ")";
  const Query q = parse_query(text + ", Z(x,y), Z(y,x).");
  EXPECT_EQ(run(q, db, {.strategy = Strategy::kMultiway}).result.count, 0U);
}

TEST(Engine, DuplicateRowsMultiplyAsInSql) {
  const Database db = make_database(2, {1, 2, 1, 2, 2, 3, 2, 3, 2, 3});
  for (const Strategy s : {Strategy::kMultiway, Strategy::kHash, Strategy::kAuto}) {
    EXPECT_EQ(run(parse_query("Q(*) :- E(a,b), E(b,c)."), db, {.strategy = s}).result.count, 6U);
  }
}

TEST(Engine, ConstantOnlyQueries) {
  const Database db = make_database(2, {1, 2, 1, 2, 5, 6});
  EXPECT_EQ(run(parse_query("Q(*) :- E(1,2), E(5,6)."), db, {}).result.count, 2U);
  EXPECT_EQ(run(parse_query("Q(*) :- E(1,2), E(6,5)."), db, {}).result.count, 0U);
  EXPECT_EQ(run(parse_query("Q(*) :- E(1,2), E(a,b)."), db, {}).result.count, 6U);
}

TEST(Engine, RejectsQueriesThatDoNotFitTheData) {
  const Database db = make_database(2, {1, 2});
  EXPECT_THROW(run(parse_query("Q(*) :- E(a)."), db, {}), QueryError);
  EXPECT_THROW(run(parse_query("Q(*) :- F(a,b)."), db, {}), QueryError);
  EXPECT_THROW(run(parse_query("Q(*) :- E(a,b)."), db, {.threads = 0}), std::invalid_argument);
}

TEST(Planner, RecognisesAcyclicQueries) {
  EXPECT_TRUE(is_acyclic({0b011, 0b110}));
  EXPECT_FALSE(is_acyclic({0b011, 0b110, 0b101}));
  EXPECT_TRUE(is_acyclic({0b011, 0b110, 0b101, 0b111}));  // the wide edge covers the triangle
  EXPECT_FALSE(is_acyclic({0b0011, 0b0110, 0b1100, 0b1001}));
}

TEST(Planner, HandlesTheLargestAllowedQuery) {
  const Database db = hub_graph(3);
  std::string text = "Q(*) :- E(v0,v1)";
  for (int i = 1; i < kMaxVariables; ++i) {
    text += ", E(v" + std::to_string(i) + ",v" + std::to_string((i + 1) % kMaxVariables) + ")";
  }
  const Query cycle = parse_query(text);
  const auto multiway = run(cycle, db, {.strategy = Strategy::kMultiway}).result.count;
  EXPECT_EQ(multiway, run(cycle, db, {.strategy = Strategy::kHash}).result.count);
  EXPECT_GT(multiway, 0U);
}

TEST(Planner, SeparatesIndependentVariablesWhenCounting) {
  const Database db = hub_graph(50);
  const Query wedge = parse_query("Q(*) :- E(a,b), E(b,c).");
  const BoundQuery bound = bind(wedge, db);
  const Estimator estimate(bound);
  EXPECT_EQ(describe(plan_multiway(bound, estimate, true), wedge), "b -> (a | c)");
  for (const VariableNode& node : plan_multiway(bound, estimate, false).nodes) {
    EXPECT_LE(node.children.size(), 1U);
  }
}

}  // namespace
}  // namespace wedge
