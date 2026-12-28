#include "wedge/query.h"

#include <gtest/gtest.h>

#include "wedge/types.h"

namespace wedge {
namespace {

TEST(ParseQuery, KeepsVariablesInOrderOfAppearance) {
  const Query q = parse_query("Q(c, a) :- E(a, b), E(b, c), a < c.");
  EXPECT_EQ(q.variables, (std::vector<std::string>{"a", "b", "c"}));
  EXPECT_EQ(q.head, (std::vector<int>{2, 0}));
  EXPECT_EQ(q.atoms.size(), 2U);
  ASSERT_EQ(q.filters.size(), 1U);
  EXPECT_EQ(q.filters[0].smaller, 0);
  EXPECT_EQ(q.filters[0].larger, 2);
}

TEST(ParseQuery, StarSelectsEveryVariable) {
  EXPECT_EQ(parse_query("Q(*):-E(x,y)").head, (std::vector<int>{0, 1}));
}

TEST(ParseQuery, ReadsConstants) {
  const Query q = parse_query("Q(a) :- E(a, -9223372036854775808), E(9223372036854775807, a).");
  EXPECT_EQ(q.atoms[0].terms[1].constant, INT64_MIN);
  EXPECT_EQ(q.atoms[1].terms[0].constant, INT64_MAX);
}

TEST(ParseQuery, FilterMayComeBeforeTheRelation) {
  EXPECT_EQ(parse_query("Q(*) :- a < b, E(a, b).").filters.size(), 1U);
}

TEST(ParseQuery, PrintedQueryParsesBackToItself) {
  const std::string text = "Q(a, b) :- E(a, b), R(b, 7, b), a < b.";
  EXPECT_EQ(to_string(parse_query(text)), text);
}

TEST(ParseQuery, RejectsMalformedInput) {
  for (const char* text : {
           "",
           "Q",
           "Q()",
           "Q(*)",
           "Q(*) :-",
           "Q(*) :- .",
           "Q(*) :- E()",
           "Q(*) :- E(a,)",
           "Q(*) :- E(a",
           "Q(*) :- E(a) extra",
           "Q(*) :- a < b.",
           "Q(z) :- E(a).",
           "Q(*) :- E(a), a < z.",
           "Q(*) :- E(a), a < a.",
           "Q(*) :- E(-).",
           "Q(*) :- E(9223372036854775808).",
           "Q(*) :- E(a),",
           "Q(*) :- E(1a).",
       }) {
    EXPECT_THROW(parse_query(text), QueryError) << text;
  }
}

TEST(ParseQuery, LimitsQuerySize) {
  std::string wide = "Q(*) :- R(v0";
  for (int i = 1; i <= kMaxVariables; ++i) wide += ",v" + std::to_string(i);
  EXPECT_THROW(parse_query(wide + ")"), QueryError);

  std::string many = "Q(*) :- E(a)";
  for (int i = 1; i <= kMaxAtoms; ++i) many += ",E(a)";
  EXPECT_THROW(parse_query(many), QueryError);
}

}  // namespace
}  // namespace wedge
