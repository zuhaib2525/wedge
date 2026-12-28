#pragma once

#include <string>

#include "wedge/database.h"
#include "wedge/query.h"
#include "wedge/result.h"

namespace wedge {

enum class Strategy {
  kAuto,      // try hash joins with a work limit, or go straight to the multiway join
  kMultiway,  // always the worst-case optimal join
  kHash,      // always hash joins, without a limit
};

struct RunOptions {
  Strategy strategy = Strategy::kAuto;
  unsigned threads = 1;
  bool count_only = true;
  // Count independent parts of the query separately and multiply. Only affects
  // counting; exposed so that benchmarks can measure it in isolation.
  bool split_independent = true;
};

struct RunReport {
  ExecutionResult result;
  bool acyclic = false;
  bool used_multiway = false;
  bool abandoned_hash = false;  // hash joins were tried first and hit their limit
  double size_bound = 0.0;      // AGM bound on the number of distinct result tuples
  std::string multiway_plan;
  std::string hash_plan;
  double multiway_cost = 0.0;  // estimates, in single-thread nanoseconds
  double hash_cost = 0.0;
  double prepare_seconds = 0.0;  // binding, planning, and building tries or hash tables
  double join_seconds = 0.0;
};

RunReport run(const Query& query, const Database& db, const RunOptions& options);

}  // namespace wedge
