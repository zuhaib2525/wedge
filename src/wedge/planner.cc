#include "wedge/planner.h"

#include <algorithm>
#include <bit>
#include <limits>
#include <map>
#include <unordered_map>

namespace wedge {
namespace {

constexpr VariableSet bit(int v) { return VariableSet{1} << v; }

// Finds the cheapest variable order by dynamic programming. A subproblem is a
// set of unbound variables together with everything bound before it.
class MultiwayPlanner {
 public:
  MultiwayPlanner(const BoundQuery& bound, const Estimator& estimate, bool split)
      : bound_(bound), estimate_(estimate), split_(split) {}

  MultiwayPlan plan() {
    MultiwayPlan result;
    for (const VariableSet group : components(bound_.all_variables())) {
      result.cost += solve(group, 0).cost;
      result.roots.push_back(emit(group, 0, result));
    }
    return result;
  }

 private:
  struct Choice {
    double cost;
    int variable;
  };

  std::vector<VariableSet> components(VariableSet remaining) const {
    if (!split_) return remaining == 0 ? std::vector<VariableSet>{} : std::vector{remaining};
    std::vector<VariableSet> result;
    while (remaining != 0) {
      VariableSet group = remaining & (~remaining + 1);
      for (VariableSet before = 0; before != group;) {
        before = group;
        for (const BoundAtom& atom : bound_.atoms) absorb(group, atom.variable_set() & remaining);
        for (const LessThan& f : bound_.query->filters) {
          absorb(group, (bit(f.smaller) | bit(f.larger)) & remaining);
        }
      }
      result.push_back(group);
      remaining &= ~group;
    }
    return result;
  }

  static void absorb(VariableSet& group, VariableSet edge) {
    if ((group & edge) != 0) group |= edge;
  }

  Choice solve(VariableSet group, VariableSet bound_before) {
    const std::uint64_t key = std::uint64_t{group} << 32 | bound_before;
    if (const auto it = memo_.find(key); it != memo_.end()) return it->second;
    Choice best{std::numeric_limits<double>::infinity(), -1};
    const double prefixes = estimate_.expected(bound_before);
    for (VariableSet rest = group; rest != 0; rest &= rest - 1) {
      const int v = std::countr_zero(rest);
      double cost = prefixes * estimate_.fanout(bound_before, v);
      for (const VariableSet child : components(group & ~bit(v))) {
        if (cost >= best.cost) break;
        cost += solve(child, bound_before | bit(v)).cost;
      }
      if (cost < best.cost || best.variable < 0) best = {cost, v};
    }
    memo_.emplace(key, best);
    return best;
  }

  int emit(VariableSet group, VariableSet bound_before, MultiwayPlan& plan) {
    const int v = solve(group, bound_before).variable;
    const int index = static_cast<int>(plan.nodes.size());
    plan.nodes.push_back({v, bound_before, {}});
    for (const VariableSet child : components(group & ~bit(v))) {
      const int child_index = emit(child, bound_before | bit(v), plan);
      plan.nodes[static_cast<std::size_t>(index)].children.push_back(child_index);
    }
    return index;
  }

  const BoundQuery& bound_;
  const Estimator& estimate_;
  const bool split_;
  std::unordered_map<std::uint64_t, Choice> memo_;
};

void describe_node(const MultiwayPlan& plan, const Query& query, int index, std::string& out) {
  const VariableNode& node = plan.nodes[static_cast<std::size_t>(index)];
  out += query.variables[static_cast<std::size_t>(node.variable)];
  if (node.children.empty()) return;
  out += " -> ";
  if (node.children.size() > 1) out += "(";
  for (std::size_t i = 0; i < node.children.size(); ++i) {
    if (i > 0) out += " | ";
    describe_node(plan, query, node.children[i], out);
  }
  if (node.children.size() > 1) out += ")";
}

}  // namespace

MultiwayPlan plan_multiway(const BoundQuery& bound, const Estimator& estimate,
                           bool split_independent) {
  MultiwayPlan plan = MultiwayPlanner(bound, estimate, split_independent).plan();
  std::map<std::vector<const Code*>, std::size_t> seen;  // by column address
  for (std::size_t a = 0; a < bound.atoms.size(); ++a) {
    TrieLayout layout;
    std::vector<const Code*> key;
    for (const VariableNode& node : plan.nodes) {
      if ((bound.atoms[a].variable_set() & bit(node.variable)) == 0) continue;
      layout.columns.push_back(bound.atoms[a].column_of(node.variable));
      key.push_back(layout.columns.back().data());
    }
    const auto [it, inserted] = seen.try_emplace(std::move(key), plan.tries.size());
    if (inserted) plan.tries.push_back(std::move(layout));
    plan.tries[it->second].atoms.push_back(a);
  }
  return plan;
}

// Greedy rather than exhaustive: with a hash join per step the first few choices
// dominate, and the caller limits the damage of a bad order at run time.
HashPlan plan_hash(const BoundQuery& bound, const Estimator& estimate) {
  const std::size_t n = bound.atoms.size();
  HashPlan best;
  best.cost = std::numeric_limits<double>::infinity();
  for (std::size_t first = 0; first < n; ++first) {
    HashPlan plan{{first}, static_cast<double>(bound.atoms[first].rows)};
    std::uint32_t used = std::uint32_t{1} << first;
    VariableSet joined = bound.atoms[first].variable_set();
    while (plan.atoms.size() < n) {
      std::size_t next = n;
      double smallest = std::numeric_limits<double>::infinity();
      bool next_connected = false;
      for (std::size_t i = 0; i < n; ++i) {
        if ((used >> i & 1) != 0) continue;
        const VariableSet set = bound.atoms[i].variable_set();
        const bool connected = (set & joined) != 0;
        const double size = estimate.joined(used | std::uint32_t{1} << i);
        const bool better = connected != next_connected ? connected : size < smallest;
        if (next == n || better) {
          next = i;
          smallest = size;
          next_connected = connected;
        }
      }
      used |= std::uint32_t{1} << next;
      joined |= bound.atoms[next].variable_set();
      plan.atoms.push_back(next);
      plan.cost += smallest;
    }
    if (plan.cost < best.cost || best.atoms.empty()) best = std::move(plan);
  }
  return best;
}

bool is_acyclic(const std::vector<VariableSet>& edges) {
  std::vector<VariableSet> left = edges;
  for (bool changed = true; changed;) {
    changed = false;
    for (std::size_t i = 0; i < left.size(); ++i) {
      VariableSet elsewhere = 0;
      for (std::size_t j = 0; j < left.size(); ++j) {
        if (j != i) elsewhere |= left[j];
      }
      const VariableSet shared = left[i] & elsewhere;
      bool is_ear = shared == 0;
      for (std::size_t j = 0; j < left.size() && !is_ear; ++j) {
        is_ear = j != i && (shared & ~left[j]) == 0;
      }
      if (!is_ear) continue;
      left.erase(left.begin() + static_cast<std::ptrdiff_t>(i));
      changed = true;
      break;
    }
  }
  return left.empty();
}

std::string describe(const MultiwayPlan& plan, const Query& query) {
  std::string out;
  for (std::size_t i = 0; i < plan.roots.size(); ++i) {
    if (i > 0) out += " | ";
    describe_node(plan, query, plan.roots[i], out);
  }
  return out;
}

std::string describe(const HashPlan& plan, const BoundQuery& bound) {
  std::string out;
  for (std::size_t i = 0; i < plan.atoms.size(); ++i) {
    if (i > 0) out += " -> ";
    out += "(";
    const BoundAtom& atom = bound.atoms[plan.atoms[i]];
    for (std::size_t c = 0; c < atom.variables.size(); ++c) {
      if (c > 0) out += ",";
      out += bound.query->variables[static_cast<std::size_t>(atom.variables[c])];
    }
    out += ")";
  }
  return out;
}

}  // namespace wedge
