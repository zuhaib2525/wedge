// Random queries over random databases, checked against a nested-loop evaluator
// that is too simple to share a bug with the engine.

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <random>
#include <set>

#include "wedge/engine.h"

namespace wedge {
namespace {

using Row = std::vector<std::int64_t>;
using Rows = std::vector<Row>;

struct Relation {
  std::string name;
  std::size_t arity;
  Rows rows;
};

struct Case {
  std::vector<Relation> relations;
  std::string text;
};

class Generator {
 public:
  explicit Generator(unsigned seed) : rng_(seed) {}

  Case make() {
    Case c;
    const int domain = pick(1, 7);
    for (int r = 0; r < 3; ++r) {
      Relation relation{
          std::string(1, static_cast<char>('R' + r)), static_cast<std::size_t>(pick(1, 3)), {}};
      const int rows = pick(0, 9) == 0 ? 0 : pick(1, 30);
      for (int i = 0; i < rows; ++i) {
        Row row;
        // A negative offset checks that codes, not values, are used as indexes.
        for (std::size_t k = 0; k < relation.arity; ++k) row.push_back(pick(0, domain) - 3);
        relation.rows.push_back(std::move(row));
      }
      c.relations.push_back(std::move(relation));
    }

    const int variables = pick(1, 5);
    std::vector<bool> used(static_cast<std::size_t>(variables));
    std::string body;
    for (int a = pick(1, 4); a > 0; --a) {
      const Relation& relation = c.relations[static_cast<std::size_t>(pick(0, 2))];
      if (!body.empty()) body += ", ";
      body += relation.name + "(";
      for (std::size_t k = 0; k < relation.arity; ++k) {
        if (k > 0) body += ",";
        if (pick(0, 11) == 0) {
          body += std::to_string(pick(0, domain) - 3);
        } else {
          const int v = pick(0, variables - 1);
          used[static_cast<std::size_t>(v)] = true;
          body += variable(v);
        }
      }
      body += ")";
    }
    std::vector<int> bound;
    for (int v = 0; v < variables; ++v) {
      if (used[static_cast<std::size_t>(v)]) bound.push_back(v);
    }
    std::string head = "*";
    if (!bound.empty() && pick(0, 1) == 0) {
      std::shuffle(bound.begin(), bound.end(), rng_);
      head.clear();
      for (int i = pick(1, static_cast<int>(bound.size())); i > 0; --i) {
        head += (head.empty() ? "" : ",") + variable(bound[static_cast<std::size_t>(i - 1)]);
      }
    }
    for (int f = pick(0, 2); f > 0 && bound.size() > 1; --f) {
      std::shuffle(bound.begin(), bound.end(), rng_);
      body += ", " + variable(bound[0]) + " < " + variable(bound[1]);
    }
    c.text = "Q(" + head + ") :- " + body + ".";
    return c;
  }

 private:
  static std::string variable(int v) { return std::string(1, static_cast<char>('a' + v)); }
  int pick(int low, int high) { return std::uniform_int_distribution<int>(low, high)(rng_); }

  std::mt19937 rng_;
};

void evaluate(const Case& c, const Query& q, std::size_t atom,
              std::vector<const std::int64_t*>& env, Rows& all, Rows& out) {
  if (atom == q.atoms.size()) {
    for (const LessThan& f : q.filters) {
      if (*env[static_cast<std::size_t>(f.smaller)] >= *env[static_cast<std::size_t>(f.larger)]) {
        return;
      }
    }
    Row full;
    for (const auto* value : env) full.push_back(*value);
    all.push_back(full);
    Row row;
    for (const int v : q.head) row.push_back(full[static_cast<std::size_t>(v)]);
    out.push_back(std::move(row));
    return;
  }
  const Atom& a = q.atoms[atom];
  const auto relation = std::find_if(c.relations.begin(), c.relations.end(),
                                     [&](const Relation& r) { return r.name == a.relation; });
  for (const Row& row : relation->rows) {
    auto next = env;
    bool matches = true;
    for (std::size_t k = 0; k < row.size() && matches; ++k) {
      const Term& term = a.terms[k];
      if (term.is_constant) {
        matches = term.constant == row[k];
        continue;
      }
      const auto*& slot = next[static_cast<std::size_t>(term.variable)];
      if (slot == nullptr) slot = &row[k];
      matches = *slot == row[k];
    }
    if (matches) evaluate(c, q, atom + 1, next, all, out);
  }
}

Rows decode(const RunReport& report, const Query& q, const Database& db) {
  Rows rows;
  for (const Codes& chunk : report.result.rows) {
    for (std::size_t i = 0; i < chunk.size(); i += q.head.size()) {
      Row row;
      for (std::size_t k = 0; k < q.head.size(); ++k) row.push_back(db.decode(chunk[i + k]));
      rows.push_back(std::move(row));
    }
  }
  return rows;
}

std::string show(const Case& c) {
  std::string out = c.text + "\n";
  for (const Relation& r : c.relations) {
    out += r.name + ":";
    for (const Row& row : r.rows) {
      out += " (";
      for (const std::int64_t v : row) out += std::to_string(v) + " ";
      out += ")";
    }
    out += "\n";
  }
  return out;
}

TEST(Property, EveryStrategyMatchesNestedLoops) {
  // WEDGE_PROPERTY_CASES raises the count for long local runs.
  const char* requested = std::getenv("WEDGE_PROPERTY_CASES");
  const unsigned cases = requested != nullptr ? static_cast<unsigned>(std::atoi(requested)) : 3000;
  for (unsigned seed = 0; seed < cases; ++seed) {
    const Case c = Generator(seed).make();
    const Query q = parse_query(c.text);
    Rows all;
    Rows expected;
    std::vector<const std::int64_t*> env(q.variables.size(), nullptr);
    evaluate(c, q, 0, env, all, expected);
    std::sort(expected.begin(), expected.end());

    DatabaseBuilder builder;
    for (const Relation& r : c.relations) {
      std::vector<std::int64_t> values;
      for (const Row& row : r.rows) values.insert(values.end(), row.begin(), row.end());
      builder.add(r.name, r.arity, std::move(values));
    }
    const Database db = builder.build();

    for (const Strategy strategy : {Strategy::kMultiway, Strategy::kHash, Strategy::kAuto}) {
      for (const unsigned threads : {1U, 3U}) {
        const std::string where = "seed " + std::to_string(seed) + ", strategy " +
                                  std::to_string(static_cast<int>(strategy)) + ", " +
                                  std::to_string(threads) + " threads\n" + show(c);
        for (const bool split : {true, false}) {
          const RunReport counted = run(q, db,
                                        {.strategy = strategy,
                                         .threads = threads,
                                         .count_only = true,
                                         .split_independent = split});
          ASSERT_EQ(counted.result.count, expected.size()) << where;
        }
        const RunReport listed =
            run(q, db, {.strategy = strategy, .threads = threads, .count_only = false});
        ASSERT_EQ(listed.result.count, expected.size()) << where;
        if (!q.head.empty()) {
          Rows actual = decode(listed, q, db);
          std::sort(actual.begin(), actual.end());
          ASSERT_EQ(actual, expected) << where;
        }
        const std::set<Row> distinct(all.begin(), all.end());
        if (!q.variables.empty() && !expected.empty()) {
          ASSERT_LE(static_cast<double>(distinct.size()), listed.size_bound * (1 + 1e-9)) << where;
        }
      }
    }
  }
}

}  // namespace
}  // namespace wedge
