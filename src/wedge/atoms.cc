#include "wedge/atoms.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "wedge/result.h"

namespace wedge {
namespace {

// Applies constants and repeated variables, leaving one column per variable.
BoundAtom filter_atom(const Atom& atom, const Table& table, const Database& db) {
  BoundAtom result;
  std::vector<std::size_t> keep;
  std::vector<std::pair<std::size_t, Code>> constants;
  std::vector<std::pair<std::size_t, std::size_t>> equal;
  bool impossible = false;
  for (std::size_t i = 0; i < atom.terms.size(); ++i) {
    const Term& term = atom.terms[i];
    if (term.is_constant) {
      const auto code = db.encode(term.constant);
      if (code) constants.emplace_back(i, *code);
      impossible |= !code;
      continue;
    }
    const auto seen = std::find(result.variables.begin(), result.variables.end(), term.variable);
    if (seen == result.variables.end()) {
      result.variables.push_back(term.variable);
      keep.push_back(i);
    } else {
      equal.emplace_back(keep[static_cast<std::size_t>(seen - result.variables.begin())], i);
    }
  }

  if (constants.empty() && equal.empty() && !impossible) {
    result.rows = table.rows;
    result.distinct = table.distinct;
    result.columns.assign(table.columns.begin(), table.columns.end());
    return result;
  }

  result.owned.resize(keep.size());
  for (std::size_t row = 0; row < table.rows && !impossible; ++row) {
    const bool matches =
        std::all_of(constants.begin(), constants.end(),
                    [&](const auto& c) { return table.columns[c.first][row] == c.second; }) &&
        std::all_of(equal.begin(), equal.end(), [&](const auto& e) {
          return table.columns[e.first][row] == table.columns[e.second][row];
        });
    if (!matches) continue;
    ++result.rows;
    for (std::size_t c = 0; c < keep.size(); ++c) {
      result.owned[c].push_back(table.columns[keep[c]][row]);
    }
  }
  for (const Codes& column : result.owned) {
    result.columns.emplace_back(column);
    result.distinct.push_back(count_distinct(column, db.domain_size()));
  }
  return result;
}

}  // namespace

VariableSet BoundAtom::variable_set() const {
  VariableSet set = 0;
  for (const int v : variables) set |= VariableSet{1} << v;
  return set;
}

CodeSpan BoundAtom::column_of(int variable) const {
  const auto it = std::find(variables.begin(), variables.end(), variable);
  return columns[static_cast<std::size_t>(it - variables.begin())];
}

BoundQuery bind(const Query& query, const Database& db) {
  BoundQuery bound;
  bound.query = &query;
  for (const Atom& atom : query.atoms) {
    const Table& table = db.table(atom.relation);
    if (table.columns.size() != atom.terms.size()) {
      throw QueryError("relation '" + atom.relation + "' has " +
                       std::to_string(table.columns.size()) + " columns, but the query uses " +
                       std::to_string(atom.terms.size()));
    }
    BoundAtom filtered = filter_atom(atom, table, db);
    if (filtered.rows == 0) bound.constant_factor = 0;
    if (!filtered.variables.empty()) {
      bound.atoms.push_back(std::move(filtered));
    } else {
      bound.constant_factor = saturating_multiply(bound.constant_factor, filtered.rows);
    }
  }
  return bound;
}

Estimator::Estimator(const BoundQuery& bound)
    : bound_(bound), bound_cache_(std::size_t{1} << bound.query->variables.size(), -1.0) {}

double Estimator::projection(std::size_t atom, VariableSet variables) const {
  const BoundAtom& a = bound_.atoms[atom];
  double product = 1.0;
  for (std::size_t c = 0; c < a.variables.size(); ++c) {
    if (variables >> a.variables[c] & 1) product *= static_cast<double>(a.distinct[c]);
  }
  return std::min(product, static_cast<double>(a.rows));
}

double Estimator::bound(VariableSet variables) const {
  double& cached = bound_cache_[variables];
  if (cached < 0.0) {
    std::vector<Edge> edges;
    for (std::size_t i = 0; i < bound_.atoms.size(); ++i) {
      edges.push_back({bound_.atoms[i].variable_set(), projection(i, variables)});
    }
    cached = agm_bound(variables, edges);
  }
  return cached;
}

double Estimator::independent(VariableSet variables, std::uint32_t atoms) const {
  const auto mentions = [&](std::size_t atom, VariableSet set) {
    return (atoms >> atom & 1) != 0 && (bound_.atoms[atom].variable_set() & set) != 0;
  };
  double size = 1.0;
  for (std::size_t i = 0; i < bound_.atoms.size(); ++i) {
    if (mentions(i, variables)) size *= projection(i, variables);
  }
  // Each shared variable is an equality between the atoms that mention it. As
  // usual, every equality divides by the larger distinct count of its two sides.
  for (int v = 0; v < static_cast<int>(bound_.query->variables.size()); ++v) {
    const VariableSet column = VariableSet{1} << v;
    if ((variables & column) == 0) continue;
    double smallest = std::numeric_limits<double>::infinity();
    double product = 1.0;
    for (std::size_t i = 0; i < bound_.atoms.size(); ++i) {
      if (!mentions(i, column)) continue;
      const double distinct = projection(i, column);
      smallest = std::min(smallest, distinct);
      product *= distinct;
    }
    if (product > 0.0 && std::isfinite(smallest)) size *= smallest / product;
  }
  return size;
}

double Estimator::expected(VariableSet variables) const {
  return std::min(independent(variables, ~std::uint32_t{0}), bound(variables));
}

double Estimator::joined(std::uint32_t atoms) const {
  VariableSet variables = 0;
  for (std::size_t i = 0; i < bound_.atoms.size(); ++i) {
    if ((atoms >> i & 1) != 0) variables |= bound_.atoms[i].variable_set();
  }
  return independent(variables, atoms);
}

double Estimator::fanout(VariableSet known, int variable) const {
  double best = std::numeric_limits<double>::infinity();
  for (std::size_t i = 0; i < bound_.atoms.size(); ++i) {
    const VariableSet set = bound_.atoms[i].variable_set();
    if ((set >> variable & 1) == 0) continue;
    const double before = projection(i, set & known);
    const double after = projection(i, (set & known) | VariableSet{1} << variable);
    best = std::min(best, before > 0.0 ? after / before : 0.0);
  }
  return best;
}

}  // namespace wedge
