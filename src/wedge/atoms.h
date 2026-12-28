#pragma once

#include <optional>
#include <vector>

#include "wedge/bound.h"
#include "wedge/database.h"
#include "wedge/query.h"

namespace wedge {

// One atom with its constants and repeated variables already applied, so that
// every column is a different variable. Columns point into the database when
// the atom needed no filtering and into `owned` otherwise.
struct BoundAtom {
  BoundAtom() = default;
  // Copying would leave `columns` pointing into the original's `owned`.
  BoundAtom(const BoundAtom&) = delete;
  BoundAtom& operator=(const BoundAtom&) = delete;
  BoundAtom(BoundAtom&&) noexcept = default;
  BoundAtom& operator=(BoundAtom&&) noexcept = default;

  std::vector<int> variables;
  std::vector<CodeSpan> columns;
  std::vector<std::size_t> distinct;
  std::size_t rows = 0;
  std::vector<Codes> owned;

  VariableSet variable_set() const;
  CodeSpan column_of(int variable) const;
};

struct BoundQuery {
  const Query* query = nullptr;
  std::vector<BoundAtom> atoms;  // only atoms that mention a variable
  // Atoms made only of constants contribute a factor and nothing else. The
  // factor is zero when any atom is empty.
  std::uint64_t constant_factor = 1;

  VariableSet all_variables() const { return (VariableSet{1} << query->variables.size()) - 1; }
};

BoundQuery bind(const Query& query, const Database& db);

// Cardinality estimates over sets of variables. Exact distinct counts are only
// known per column, so wider projections use the smaller of the row count and
// the product of the column counts.
class Estimator {
 public:
  explicit Estimator(const BoundQuery& bound);

  // Upper bound on the number of distinct tuples in the projection.
  double projection(std::size_t atom, VariableSet variables) const;
  // Worst case over all databases with these statistics.
  double bound(VariableSet variables) const;
  // Expected number of distinct assignments to `variables` that every atom
  // allows, assuming uniform and independent columns. Never above the bound.
  double expected(VariableSet variables) const;
  // Expected number of tuples after joining just these atoms, given as a bit
  // set, under the same assumptions.
  double joined(std::uint32_t atoms) const;
  // Expected number of values to look at when extending an assignment of `known`
  // with `variable`, using whichever atom offers the fewest.
  double fanout(VariableSet known, int variable) const;

 private:
  double independent(VariableSet variables, std::uint32_t atoms) const;

  const BoundQuery& bound_;
  mutable std::vector<double> bound_cache_;
};

}  // namespace wedge
