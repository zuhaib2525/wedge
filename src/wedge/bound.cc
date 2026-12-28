#include "wedge/bound.h"

#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace wedge {
namespace {

constexpr double kEpsilon = 1e-9;

// Maximises sum(x) subject to A x <= b and x >= 0, where b >= 0, so the origin
// is feasible and no first phase is needed. Bland's rule prevents cycling.
double maximise_sum(std::vector<std::vector<double>> a, std::vector<double> b) {
  const std::size_t rows = a.size();
  const std::size_t columns = a.front().size();
  // One slack variable per row, basic at the start.
  std::vector<double> cost(columns + rows, 0.0);
  std::vector<std::size_t> basis(rows);
  for (std::size_t c = 0; c < columns; ++c) cost[c] = -1.0;
  for (std::size_t r = 0; r < rows; ++r) {
    a[r].resize(columns + rows, 0.0);
    a[r][columns + r] = 1.0;
    basis[r] = columns + r;
  }

  double objective = 0.0;
  while (true) {
    std::size_t enter = 0;
    while (enter < cost.size() && cost[enter] >= -kEpsilon) ++enter;
    if (enter == cost.size()) return objective;

    std::size_t leave = rows;
    double best = std::numeric_limits<double>::infinity();
    for (std::size_t r = 0; r < rows; ++r) {
      if (a[r][enter] <= kEpsilon) continue;
      const double ratio = b[r] / a[r][enter];
      if (ratio < best - kEpsilon ||
          (ratio < best + kEpsilon && leave != rows && basis[r] < basis[leave])) {
        best = ratio;
        leave = r;
      }
    }
    if (leave == rows) throw std::invalid_argument("agm_bound: a variable is in no edge");

    const double pivot = a[leave][enter];
    for (double& value : a[leave]) value /= pivot;
    b[leave] /= pivot;
    for (std::size_t r = 0; r < rows; ++r) {
      const double factor = a[r][enter];
      if (r == leave || factor == 0.0) continue;
      for (std::size_t c = 0; c < cost.size(); ++c) a[r][c] -= factor * a[leave][c];
      b[r] -= factor * b[leave];
    }
    const double factor = cost[enter];
    for (std::size_t c = 0; c < cost.size(); ++c) cost[c] -= factor * a[leave][c];
    objective -= factor * b[leave];
    basis[leave] = enter;
  }
}

}  // namespace

// The bound is 2^(minimum fractional edge cover weighted by log |R|). Solving
// the dual, a fractional vertex packing, gives the same value and starts from a
// feasible point.
double agm_bound(VariableSet variables, const std::vector<Edge>& edges) {
  if (variables == 0) return 1.0;
  std::vector<std::vector<double>> a;
  std::vector<double> b;
  for (const Edge& edge : edges) {
    const VariableSet covered = edge.variables & variables;
    if (covered == 0) continue;
    if (edge.size <= 0.0) return 0.0;
    std::vector<double> row;
    for (VariableSet rest = variables; rest != 0; rest &= rest - 1) {
      row.push_back((covered & rest & (~rest + 1)) != 0 ? 1.0 : 0.0);
    }
    a.push_back(std::move(row));
    b.push_back(std::log2(edge.size));
  }
  if (a.empty()) throw std::invalid_argument("agm_bound: a variable is in no edge");
  return std::exp2(maximise_sum(std::move(a), std::move(b)));
}

}  // namespace wedge
