#include "wedge/multiway_join.h"

#include <algorithm>

#include "wedge/intersect.h"
#include "wedge/task_pool.h"

namespace wedge {
namespace {

// A first variable whose second-variable candidate list is at least this long
// is split into pieces so that one hub vertex cannot occupy a single thread.
constexpr std::size_t kSplitThreshold = 512;
constexpr std::size_t kSplitSize = 64;

}  // namespace

struct MultiwayJoin::Task {
  std::size_t begin;  // range of first-variable candidates
  std::size_t end;
  // For a split task, begin + 1 == end and this is a range of second-variable
  // candidates. Empty otherwise.
  std::size_t split_begin = 0;
  std::size_t split_end = 0;
};

MultiwayJoin::MultiwayJoin(const BoundQuery& bound, const MultiwayPlan& plan,
                           std::size_t domain_size, unsigned threads)
    : bound_(bound), roots_(plan.roots) {
  for (const VariableNode& node : plan.nodes) {
    Step step;
    step.variable = node.variable;
    step.children = node.children;
    for (const LessThan& f : bound.query->filters) {
      if (f.larger == step.variable && node.ancestors >> f.smaller & 1) {
        step.smaller.push_back(f.smaller);
      }
      if (f.smaller == step.variable && node.ancestors >> f.larger & 1) {
        step.larger.push_back(f.larger);
      }
    }
    steps_.push_back(std::move(step));
  }

  tries_.resize(bound.atoms.size());
  std::deque<const TrieLayout*> pending;
  for (const TrieLayout& layout : plan.tries) pending.push_back(&layout);
  const auto builders = std::min(threads, static_cast<unsigned>(pending.size()));
  TaskQueue<const TrieLayout*> queue(std::move(pending));
  run_workers(builders, [&](unsigned) {
    queue.drain([&](const TrieLayout* layout) {
      const auto trie = std::make_shared<const Trie>(layout->columns, domain_size);
      for (const std::size_t atom : layout->atoms) tries_[atom] = trie;
    });
  });
  queue.rethrow();

  std::vector<std::uint32_t> next_level(bound.atoms.size(), 0);
  for (Step& step : steps_) {
    for (std::size_t a = 0; a < bound.atoms.size(); ++a) {
      if ((bound.atoms[a].variable_set() >> step.variable & 1) == 0) continue;
      const std::uint32_t level = next_level[a]++;
      const bool last = level + 1 == tries_[a]->depth();
      const Operand operand{static_cast<std::uint32_t>(a), level,
                            !last || tries_[a]->has_duplicates(), last};
      (level == 0 ? step.first_level : step.deeper).push_back(operand);
    }
    const auto unneeded = [](const Operand& o) { return !o.needs_entry; };
    step.only_membership =
        std::all_of(step.first_level.begin(), step.first_level.end(), unneeded) &&
        std::all_of(step.deeper.begin(), step.deeper.end(), unneeded);
  }
}

class MultiwayJoin::Worker {
 public:
  explicit Worker(const MultiwayJoin& join)
      : join_(join),
        assignment_(join.bound_.query->variables.size()),
        ranges_(join.tries_.size()),
        scratch_(join.steps_.size()) {
    for (std::size_t a = 0; a < ranges_.size(); ++a) ranges_[a].resize(join.tries_[a]->depth());
    for (std::size_t i = 0; i < scratch_.size(); ++i) {
      scratch_[i].cursors.resize(join.steps_[i].deeper.size());
    }
  }

  std::uint64_t work = 0;
  Codes rows;

  // Values of this step's variable that every deeper operand allows. The
  // first-level operands are checked later, one lookup per value.
  CodeSpan candidates(int index) {
    const Step& step = join_.steps_[static_cast<std::size_t>(index)];
    Scratch& scratch = scratch_[static_cast<std::size_t>(index)];
    gather(step, scratch);
    auto& lists = scratch.lists;
    work += lists.front().size();
    CodeSpan current = lists.front();
    for (std::size_t i = 1; i < lists.size() && !current.empty(); ++i) {
      Codes& out = scratch.buffer[i % 2];
      reserve(out, current.size());
      current = {out.data(), intersect(current, lists[i], out.data())};
    }
    return current;
  }

  std::uint64_t count(int index) {
    const Step& step = join_.steps_[static_cast<std::size_t>(index)];
    if (step.children.empty() && step.only_membership && step.first_level.empty()) {
      return count_last(index);
    }
    return count_over(index, candidates(index));
  }

  std::uint64_t count_over(int index, CodeSpan values) {
    const Step& step = join_.steps_[static_cast<std::size_t>(index)];
    std::uint64_t total = 0;
    for_each_match(index, values, [&](std::uint64_t weight) {
      std::uint64_t product = weight;
      for (const int child : step.children) {
        if (product == 0) break;
        product = saturating_multiply(product, count(child));
      }
      total = saturating_add(total, product);
    });
    return total;
  }

  std::uint64_t emit_over(int index, CodeSpan values, std::uint64_t copies) {
    const Step& step = join_.steps_[static_cast<std::size_t>(index)];
    std::uint64_t total = 0;
    for_each_match(index, values, [&](std::uint64_t weight) {
      const std::uint64_t repeated = saturating_multiply(copies, weight);
      if (!step.children.empty()) {
        const int child = step.children.front();
        total = saturating_add(total, emit_over(child, candidates(child), repeated));
        return;
      }
      for (std::uint64_t i = 0; i < repeated; ++i) {
        for (const int v : join_.bound_.query->head) {
          rows.push_back(assignment_[static_cast<std::size_t>(v)]);
        }
      }
      total = saturating_add(total, repeated);
    });
    return total;
  }

  // Binds one value of a root step without running anything below it. Returns
  // the row weight, or zero when some first-level operand rejects the value.
  std::uint64_t bind_root(int index, Code value) {
    const Step& step = join_.steps_[static_cast<std::size_t>(index)];
    std::uint64_t weight = 1;
    if (!bind_first_level(step, value, weight)) return 0;
    assignment_[static_cast<std::size_t>(step.variable)] = value;
    return weight;
  }

 private:
  struct Scratch {
    std::vector<CodeSpan> lists;
    Codes buffer[2];
    std::vector<std::size_t> cursors;
  };

  static void reserve(Codes& buffer, std::size_t matches) {
    if (buffer.size() < matches + kIntersectSlack) buffer.resize(matches + kIntersectSlack);
  }

  // Collects the lists to intersect, shortest first and cut to the range that
  // the query's comparisons allow.
  void gather(const Step& step, Scratch& scratch) const {
    auto& lists = scratch.lists;
    lists.clear();
    for (const Operand& o : step.deeper) {
      lists.push_back(join_.tries_[o.atom]->keys(o.level, ranges_[o.atom][o.level]));
    }
    if (lists.empty()) lists.push_back(join_.root_candidates(step));
    for (CodeSpan& list : lists) {
      for (const int v : step.smaller) {
        const Code bound = assignment_[static_cast<std::size_t>(v)];
        const auto first = std::upper_bound(list.begin(), list.end(), bound);
        list = list.subspan(static_cast<std::size_t>(first - list.begin()));
      }
      for (const int v : step.larger) {
        const Code bound = assignment_[static_cast<std::size_t>(v)];
        const auto last = std::lower_bound(list.begin(), list.end(), bound);
        list = list.first(static_cast<std::size_t>(last - list.begin()));
      }
    }
    std::sort(lists.begin(), lists.end(),
              [](CodeSpan a, CodeSpan b) { return a.size() < b.size(); });
  }

  // The innermost count needs no values, only how many there are.
  std::uint64_t count_last(int index) {
    const Step& step = join_.steps_[static_cast<std::size_t>(index)];
    Scratch& scratch = scratch_[static_cast<std::size_t>(index)];
    gather(step, scratch);
    const auto& lists = scratch.lists;
    work += lists.front().size();
    CodeSpan current = lists.front();
    if (lists.size() == 1) return current.size();
    for (std::size_t i = 1; i + 1 < lists.size(); ++i) {
      if (current.empty()) return 0;
      Codes& out = scratch.buffer[i % 2];
      reserve(out, current.size());
      current = {out.data(), intersect(current, lists[i], out.data())};
    }
    return intersect_count(current, lists.back());
  }

  bool bind_first_level(const Step& step, Code value, std::uint64_t& weight) {
    for (const Operand& o : step.first_level) {
      const Trie& trie = *join_.tries_[o.atom];
      const std::uint32_t entry = trie.find_root(value);
      if (entry == Trie::kAbsent) return false;
      if (o.needs_entry) descend(o, trie, entry, weight);
    }
    return true;
  }

  void descend(const Operand& o, const Trie& trie, std::uint32_t entry, std::uint64_t& weight) {
    if (o.is_last_level) {
      weight = saturating_multiply(weight, trie.multiplicity(entry));
    } else {
      ranges_[o.atom][o.level + 1] = trie.children(o.level, entry);
    }
  }

  // Calls visit(weight) for each value that all operands accept, with the
  // assignment and the child ranges set up for the steps below.
  template <typename Visit>
  void for_each_match(int index, CodeSpan values, Visit&& visit) {
    const Step& step = join_.steps_[static_cast<std::size_t>(index)];
    auto& cursors = scratch_[static_cast<std::size_t>(index)].cursors;
    std::fill(cursors.begin(), cursors.end(), 0);
    for (const Code value : values) {
      std::uint64_t weight = 1;
      if (!bind_first_level(step, value, weight)) continue;
      for (std::size_t i = 0; i < step.deeper.size(); ++i) {
        const Operand& o = step.deeper[i];
        if (!o.needs_entry) continue;
        const Trie& trie = *join_.tries_[o.atom];
        const Range range = ranges_[o.atom][o.level];
        // Candidates come in increasing order, so each cursor only moves forward.
        cursors[i] = gallop(trie.keys(o.level, range), cursors[i], value);
        descend(o, trie, range.begin + static_cast<std::uint32_t>(cursors[i]), weight);
      }
      assignment_[static_cast<std::size_t>(step.variable)] = value;
      visit(weight);
    }
  }

  const MultiwayJoin& join_;
  Codes assignment_;                        // by variable
  std::vector<std::vector<Range>> ranges_;  // by atom, then level
  std::vector<Scratch> scratch_;            // by step
};

CodeSpan MultiwayJoin::root_candidates(const Step& step) const {
  CodeSpan smallest;
  for (const Operand& o : step.first_level) {
    const CodeSpan keys = tries_[o.atom]->keys(0);
    if (smallest.data() == nullptr || keys.size() < smallest.size()) smallest = keys;
  }
  return smallest;
}

std::uint64_t MultiwayJoin::run_tree(int root, const ExecutionOptions& options,
                                     ExecutionResult& result) const {
  const Step& step = steps_[static_cast<std::size_t>(root)];
  const CodeSpan values = root_candidates(step);
  const std::uint64_t copies = options.count_only ? 1 : bound_.constant_factor;

  // Splitting on the second variable is only sound when it is the sole child:
  // with several, the partial sums would have to be multiplied, not added.
  const bool can_split = options.threads > 1 && step.children.size() == 1 &&
                         !steps_[static_cast<std::size_t>(step.children[0])].children.empty();

  const std::size_t morsel =
      std::clamp<std::size_t>(values.size() / (options.threads * 64), 1, 1024);
  std::deque<Task> tasks;
  for (std::size_t begin = 0; begin < values.size(); begin += morsel) {
    tasks.push_back({begin, std::min(begin + morsel, values.size())});
  }

  TaskQueue<Task> queue(std::move(tasks));
  std::vector<ExecutionResult> partial(options.threads);
  run_workers(options.threads, [&](unsigned id) {
    Worker worker(*this);
    std::uint64_t total = 0;
    const auto run = [&](int index, CodeSpan list, std::uint64_t weight) {
      total = saturating_add(
          total, options.count_only ? saturating_multiply(weight, worker.count_over(index, list))
                                    : worker.emit_over(index, list, weight));
    };
    queue.drain([&](const Task& task) {
      if (!can_split) {
        worker.work += task.end - task.begin;
        run(root, values.subspan(task.begin, task.end - task.begin), copies);
        return;
      }
      const int second = step.children.front();
      for (std::size_t i = task.begin; i < task.end; ++i) {
        const std::uint64_t weight = worker.bind_root(root, values[i]);
        if (weight == 0) continue;
        const CodeSpan list = worker.candidates(second);
        if (task.split_end != 0) {
          run(second, list.subspan(task.split_begin, task.split_end - task.split_begin),
              saturating_multiply(weight, copies));
        } else if (list.size() < kSplitThreshold) {
          run(second, list, saturating_multiply(weight, copies));
        } else {
          for (std::size_t b = 0; b < list.size(); b += kSplitSize) {
            queue.push({i, i + 1, b, std::min(b + kSplitSize, list.size())});
          }
        }
      }
    });
    partial[id] = {total, worker.work, {}};
    if (!options.count_only) partial[id].rows.push_back(std::move(worker.rows));
  });
  queue.rethrow();

  std::uint64_t total = 0;
  for (ExecutionResult& p : partial) {
    total = saturating_add(total, p.count);
    result.work += p.work;
    for (Codes& rows : p.rows) result.rows.push_back(std::move(rows));
  }
  return total;
}

ExecutionResult MultiwayJoin::run(const ExecutionOptions& options) const {
  ExecutionResult result;
  result.count = options.count_only ? bound_.constant_factor : 1;
  for (const int root : roots_) {
    if (result.count == 0) break;
    result.count = saturating_multiply(result.count, run_tree(root, options, result));
  }
  require_exact(result.count);
  return result;
}

}  // namespace wedge
