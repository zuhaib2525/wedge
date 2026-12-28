#include "wedge/database.h"

#include <gtest/gtest.h>

namespace wedge {
namespace {

using Values = std::vector<std::int64_t>;

TEST(ParseRows, AcceptsCommonGraphFormats) {
  EXPECT_EQ(parse_rows("# comment\n1 2\n3\t4\r\n\n5,6").values, (Values{1, 2, 3, 4, 5, 6}));
  EXPECT_EQ(parse_rows("id_1,id_2\n1,2\n").values, (Values{1, 2}));
  EXPECT_EQ(parse_rows("").arity, 0U);
}

TEST(ParseRows, RejectsBadData) {
  EXPECT_THROW(parse_rows("1 2\nx y\n"), LoadError);
  EXPECT_THROW(parse_rows("1 2\n3\n"), LoadError);
  EXPECT_THROW(parse_rows("1 2\n3 4x\n"), LoadError);
  EXPECT_THROW(parse_rows("1\n9223372036854775808\n"), LoadError);
}

TEST(Database, EncodingPreservesOrderAcrossRelations) {
  DatabaseBuilder builder;
  builder.add("R", 1, {INT64_MAX, -7, 3});
  builder.add("S", 2, {3, INT64_MIN, 100, 3});
  const Database db = builder.build();
  ASSERT_EQ(db.domain_size(), 5U);
  for (Code c = 1; c < db.domain_size(); ++c) EXPECT_LT(db.decode(c - 1), db.decode(c));
  EXPECT_EQ(db.encode(3), db.table("S").columns[0][0]);
  EXPECT_FALSE(db.encode(4).has_value());
  EXPECT_EQ(db.table("S").distinct, (std::vector<std::size_t>{2, 2}));
}

TEST(Database, RejectsInvalidRelations) {
  DatabaseBuilder builder;
  EXPECT_THROW(builder.add("R", 2, {1, 2, 3}), LoadError);
  EXPECT_THROW(builder.add("R", 0, {}), LoadError);
  builder.add("R", 1, {1});
  EXPECT_THROW(builder.add("R", 1, {2}), LoadError);
  EXPECT_THROW(builder.build().table("missing"), QueryError);
}

}  // namespace
}  // namespace wedge
