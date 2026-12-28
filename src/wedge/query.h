#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace wedge {

struct Term {
  bool is_constant = false;
  int variable = -1;
  std::int64_t constant = 0;
};

struct Atom {
  std::string relation;
  std::vector<Term> terms;
};

struct LessThan {
  int smaller;
  int larger;
};

// A conjunctive query over integer relations, with bag semantics as in SQL.
struct Query {
  std::vector<std::string> variables;
  std::vector<int> head;
  std::vector<Atom> atoms;
  std::vector<LessThan> filters;
};

inline constexpr int kMaxVariables = 12;
inline constexpr int kMaxAtoms = 24;

// Grammar:
//   query  := name '(' ('*' | var {',' var}) ')' ':-' item {',' item} ['.']
//   item   := name '(' term {',' term} ')' | var '<' var
//   term   := var | integer
// Throws QueryError with the byte offset of the problem.
Query parse_query(std::string_view text);

std::string to_string(const Query& query);

}  // namespace wedge
