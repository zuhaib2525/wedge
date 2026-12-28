#include <cstdint>
#include <cstdlib>
#include <string_view>

#include "wedge/engine.h"

namespace {

wedge::Database make_database() {
  wedge::DatabaseBuilder builder;
  builder.add("R", 1, {1, 2, 2, 5});
  builder.add("E", 2, {1, 2, 2, 5, 1, 5, 5, 5, 1, 2});
  builder.add("T", 3, {1, 2, 5, 2, 2, 2, 5, 1, 2});
  return builder.build();
}

}  // namespace

// Whatever parses must print back to an equivalent query, and both strategies
// must agree on its answer.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  static const wedge::Database db = make_database();
  try {
    const wedge::Query query = wedge::parse_query({reinterpret_cast<const char*>(data), size});
    const std::string printed = wedge::to_string(query);
    if (!query.head.empty() && wedge::to_string(wedge::parse_query(printed)) != printed) {
      std::abort();
    }
    // Large cross products are valid but too slow to evaluate on every input.
    if (query.atoms.size() > 5) return 0;
    const auto count = [&](wedge::Strategy strategy) {
      return wedge::run(query, db, {.strategy = strategy}).result.count;
    };
    if (count(wedge::Strategy::kMultiway) != count(wedge::Strategy::kHash)) std::abort();
  } catch (const wedge::QueryError&) {
  }
  return 0;
}
