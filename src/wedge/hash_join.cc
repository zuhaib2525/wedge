#include "wedge/hash_join.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <numeric>

#include "wedge/task_pool.h"

namespace wedge {
namespace {

constexpr std::size_t kMorselRows = 4096;
constexpr std::uint64_t kLimitCheckInterval = 4096;

std::uint64_t mix(std::uint64_t hash, Code value) {
  hash = (hash ^ value) * 0x9E3779B97F4A7C15ULL;
  return hash ^ hash >> 32;
}

}  // namespace

HashJoin::HashJoin(const BoundQuery& bound, const HashPlan& plan) : bound_(bound) {
  VariableSet known = 0;
  for (std::size_t s = 0; s < plan.atoms.size(); ++s) {
    const BoundAtom& atom = bound.atoms[plan.atoms[s]];
    Step step;
    for (const int v : atom.variables) (known >> v & 1 ? step.key : step.payload).push_back(v);
    const VariableSet after = known | atom.variable_set();
    for (const LessThan& f : bound.query->filters) {
      const VariableSet both = VariableSet{1} << f.smaller | VariableSet{1} << f.larger;
      if ((both & ~after) == 0 && (both & ~known) != 0) step.filters.push_back(f);
    }
    known = after;

    std::vector<CodeSpan> columns;
    for (const int v : step.key) columns.push_back(atom.column_of(v));
    for (const int v : step.payload) columns.push_back(atom.column_of(v));
    const std::size_t width = columns.size();
    step.entries.resize(atom.rows * width);
    if (s == 0) {
      for (std::size_t row = 0; row < atom.rows; ++row) {
        for (std::size_t c = 0; c < width; ++c) step.entries[row * width + c] = columns[c][row];
      }
      steps_.push_back(std::move(step));
      continue;
    }

    // A counting sort by bucket keeps every bucket contiguous in memory.
    const std::size_t buckets = std::bit_ceil(std::max<std::size_t>(atom.rows, 1));
    step.bucket_start.assign(buckets + 1, 0);
    std::vector<std::uint32_t> bucket_of(atom.rows);
    for (std::size_t row = 0; row < atom.rows; ++row) {
      std::uint64_t hash = 0;
      for (std::size_t c = 0; c < step.key.size(); ++c) hash = mix(hash, columns[c][row]);
      bucket_of[row] = static_cast<std::uint32_t>(hash & (buckets - 1));
      ++step.bucket_start[bucket_of[row] + 1];
    }
    std::partial_sum(step.bucket_start.begin(), step.bucket_start.end(), step.bucket_start.begin());
    std::vector<std::uint32_t> next(step.bucket_start.begin(), step.bucket_start.end() - 1);
    for (std::size_t row = 0; row < atom.rows; ++row) {
      const std::size_t slot = next[bucket_of[row]]++;
      for (std::size_t c = 0; c < width; ++c) step.entries[slot * width + c] = columns[c][row];
    }
    steps_.push_back(std::move(step));
  }
}

class HashJoin::Worker {
 public:
  Worker(const HashJoin& join, bool count_only, std::uint64_t limit,
         std::atomic<std::uint64_t>& shared_work)
      : join_(join),
        count_only_(count_only),
        limit_(limit),
        shared_work_(shared_work),
        assignment_(join.bound_.query->variables.size()) {}

  std::uint64_t count = 0;
  Codes rows;

  // Returns false once the shared work limit has been passed.
  bool scan(std::size_t begin, std::size_t end) {
    const Step& first = join_.steps_.front();
    return extend(0, first.entries.data() + begin * first.payload.size(), end - begin);
  }

  void flush() {
    shared_work_.fetch_add(unreported_, std::memory_order_relaxed);
    unreported_ = 0;
  }

 private:
  bool extend(std::size_t index, const Code* entry, std::size_t entries) {
    const Step& step = join_.steps_[index];
    const std::size_t width = step.key.size() + step.payload.size();
    for (std::size_t i = 0; i < entries; ++i, entry += width) {
      if (!key_matches(step, entry)) continue;
      if (++unreported_ == kLimitCheckInterval) {
        flush();
        if (shared_work_.load(std::memory_order_relaxed) > limit_) return false;
      }
      for (std::size_t c = 0; c < step.payload.size(); ++c) {
        value(step.payload[c]) = entry[step.key.size() + c];
      }
      if (!passes(step)) continue;
      if (index + 1 == join_.steps_.size()) {
        produce();
      } else if (!probe(index + 1)) {
        return false;
      }
    }
    return true;
  }

  bool probe(std::size_t index) {
    const Step& step = join_.steps_[index];
    std::uint64_t hash = 0;
    for (const int v : step.key) hash = mix(hash, value(v));
    const std::size_t bucket = hash & (step.bucket_start.size() - 2);
    const std::size_t begin = step.bucket_start[bucket];
    const std::size_t end = step.bucket_start[bucket + 1];
    const std::size_t width = step.key.size() + step.payload.size();
    return extend(index, step.entries.data() + begin * width, end - begin);
  }

  bool key_matches(const Step& step, const Code* entry) {
    for (std::size_t c = 0; c < step.key.size(); ++c) {
      if (entry[c] != value(step.key[c])) return false;
    }
    return true;
  }

  bool passes(const Step& step) {
    return std::all_of(step.filters.begin(), step.filters.end(),
                       [&](const LessThan& f) { return value(f.smaller) < value(f.larger); });
  }

  void produce() {
    const std::uint64_t copies = join_.bound_.constant_factor;
    count = saturating_add(count, copies);
    if (count_only_) return;
    for (std::uint64_t i = 0; i < copies; ++i) {
      for (const int v : join_.bound_.query->head) rows.push_back(value(v));
    }
  }

  Code& value(int variable) { return assignment_[static_cast<std::size_t>(variable)]; }

  const HashJoin& join_;
  const bool count_only_;
  const std::uint64_t limit_;
  std::atomic<std::uint64_t>& shared_work_;
  std::uint64_t unreported_ = 0;
  Codes assignment_;
};

std::optional<ExecutionResult> HashJoin::run(const ExecutionOptions& options,
                                             std::uint64_t work_limit) const {
  const Step& first = steps_.front();
  const std::size_t rows = first.entries.size() / first.payload.size();
  std::deque<std::size_t> morsels;
  for (std::size_t begin = 0; begin < rows; begin += kMorselRows) morsels.push_back(begin);
  TaskQueue<std::size_t> queue(std::move(morsels));

  std::atomic<std::uint64_t> work{0};
  std::atomic<bool> over_limit{false};
  std::vector<ExecutionResult> partial(options.threads);
  run_workers(options.threads, [&](unsigned id) {
    Worker worker(*this, options.count_only, work_limit, work);
    queue.drain([&](std::size_t begin) {
      if (!worker.scan(begin, std::min(begin + kMorselRows, rows))) {
        over_limit.store(true, std::memory_order_relaxed);
        queue.cancel();
      }
    });
    worker.flush();
    partial[id].count = worker.count;
    if (!options.count_only) partial[id].rows.push_back(std::move(worker.rows));
  });
  queue.rethrow();
  if (over_limit) return std::nullopt;

  ExecutionResult result;
  result.work = work;
  for (ExecutionResult& p : partial) {
    result.count = saturating_add(result.count, p.count);
    for (Codes& chunk : p.rows) result.rows.push_back(std::move(chunk));
  }
  require_exact(result.count);
  return result;
}

}  // namespace wedge
