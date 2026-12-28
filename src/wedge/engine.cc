#include "wedge/engine.h"

#include <algorithm>
#include <chrono>
#include <limits>

#include "wedge/hash_join.h"
#include "wedge/multiway_join.h"
#include "wedge/planner.h"

namespace wedge {
namespace {

// Rough single-thread costs in nanoseconds, used only to choose a strategy.
// docs/DESIGN.md records how they were measured.
constexpr double kTrieRow = 40.0;
constexpr double kCandidate = 7.0;
constexpr double kHashRow = 15.0;
constexpr double kHashTuple = 40.0;

class Stopwatch {
 public:
  double lap() {
    const auto now = std::chrono::steady_clock::now();
    const double seconds = std::chrono::duration<double>(now - last_).count();
    last_ = now;
    return seconds;
  }

 private:
  std::chrono::steady_clock::time_point last_ = std::chrono::steady_clock::now();
};

std::uint64_t to_limit(double work) {
  constexpr double kMax = 9.0e18;
  return static_cast<std::uint64_t>(std::clamp(work, 1.0, kMax));
}

}  // namespace

RunReport run(const Query& query, const Database& db, const RunOptions& options) {
  if (options.threads == 0) throw std::invalid_argument("run: at least one thread is required");
  Stopwatch watch;
  RunReport report;
  const BoundQuery bound = bind(query, db);
  if (bound.constant_factor == 0) return report;
  if (bound.atoms.empty()) {
    require_exact(bound.constant_factor);
    report.result.count = bound.constant_factor;
    return report;
  }

  const Estimator estimate(bound);
  const ExecutionOptions execution{options.threads, options.count_only};
  std::vector<VariableSet> edges;
  for (const BoundAtom& atom : bound.atoms) edges.push_back(atom.variable_set());
  report.acyclic = is_acyclic(edges);
  report.size_bound = estimate.bound(bound.all_variables());

  const MultiwayPlan multiway =
      plan_multiway(bound, estimate, options.count_only && options.split_independent);
  const HashPlan hash = plan_hash(bound, estimate);
  report.multiway_plan = describe(multiway, query);
  report.hash_plan = describe(hash, bound);
  report.multiway_cost = kCandidate * multiway.cost;
  for (const TrieLayout& trie : multiway.tries) {
    report.multiway_cost += kTrieRow * static_cast<double>(trie.columns.front().size());
  }
  report.hash_cost = kHashTuple * hash.cost;
  for (const BoundAtom& atom : bound.atoms) {
    report.hash_cost += kHashRow * static_cast<double>(atom.rows);
  }

  // The estimates assume uniform data, which real graphs are not, so a hash plan
  // that looks cheaper is only given as much time as the alternative is expected
  // to need. A wrong guess then costs at most about that much extra.
  const bool try_hash =
      options.strategy == Strategy::kHash ||
      (options.strategy == Strategy::kAuto && report.hash_cost < report.multiway_cost);
  if (try_hash) {
    const std::uint64_t limit = options.strategy == Strategy::kHash
                                    ? std::numeric_limits<std::uint64_t>::max()
                                    : to_limit(report.multiway_cost / kHashTuple);
    const HashJoin join(bound, hash);
    report.prepare_seconds += watch.lap();
    std::optional<ExecutionResult> result = join.run(execution, limit);
    report.join_seconds += watch.lap();
    if (result) {
      report.result = std::move(*result);
      return report;
    }
    report.abandoned_hash = true;
  }

  report.used_multiway = true;
  const MultiwayJoin join(bound, multiway, db.domain_size(), options.threads);
  report.prepare_seconds += watch.lap();
  report.result = join.run(execution);
  report.join_seconds += watch.lap();
  return report;
}

}  // namespace wedge
