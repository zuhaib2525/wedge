#include <charconv>
#include <cstdio>
#include <exception>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "wedge/engine.h"

namespace {

constexpr std::string_view kUsage = R"(usage: wedge [options] QUERY

  wedge --load E=graph.txt 'Q(*) :- E(a,b), E(b,c), E(a,c).'

options:
  --load NAME=PATH   load a relation from a text file (repeatable)
  --rows             print the result rows instead of their number
  --strategy S       auto (default), multiway or hash
  --threads N        default: one per hardware thread
  --no-split         count without splitting the query into independent parts
  --repeat N         run the query N times; with --explain, report each run
  --explain          print the plan, its cost and timings to standard error
  --help             show this message
)";

struct Usage : std::runtime_error {
  using std::runtime_error::runtime_error;
};

struct Arguments {
  std::string query;
  std::vector<std::pair<std::string, std::string>> relations;
  wedge::RunOptions run;
  unsigned repeat = 1;
  bool explain = false;
  bool help = false;
};

unsigned parse_count(std::string_view flag, std::string_view text) {
  unsigned value = 0;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc{} || end != text.data() + text.size() || value == 0 || value > 1024) {
    throw Usage(std::string(flag) + " needs a number from 1 to 1024");
  }
  return value;
}

wedge::Strategy parse_strategy(std::string_view text) {
  if (text == "auto") return wedge::Strategy::kAuto;
  if (text == "multiway") return wedge::Strategy::kMultiway;
  if (text == "hash") return wedge::Strategy::kHash;
  throw Usage("unknown strategy '" + std::string(text) + "'");
}

Arguments parse_arguments(int argc, char** argv) {
  Arguments args;
  args.run.threads = std::max(1U, std::thread::hardware_concurrency());
  for (int i = 1; i < argc; ++i) {
    const std::string_view flag = argv[i];
    const auto value = [&]() -> std::string {
      if (++i == argc) throw Usage(std::string(flag) + " needs a value");
      return argv[i];
    };
    if (flag == "--help") {
      args.help = true;
    } else if (flag == "--load") {
      const std::string spec = value();
      const std::size_t equals = spec.find('=');
      if (equals == std::string::npos) throw Usage("--load needs NAME=PATH");
      args.relations.emplace_back(spec.substr(0, equals), spec.substr(equals + 1));
    } else if (flag == "--rows") {
      args.run.count_only = false;
    } else if (flag == "--strategy") {
      args.run.strategy = parse_strategy(value());
    } else if (flag == "--threads") {
      args.run.threads = parse_count(flag, value());
    } else if (flag == "--repeat") {
      args.repeat = parse_count(flag, value());
    } else if (flag == "--no-split") {
      args.run.split_independent = false;
    } else if (flag == "--explain") {
      args.explain = true;
    } else if (flag.starts_with("--")) {
      throw Usage("unknown option " + std::string(flag));
    } else if (args.query.empty()) {
      args.query = flag;
    } else {
      throw Usage("only one query can be given");
    }
  }
  if (args.query.empty() && !args.help) throw Usage("no query given");
  return args;
}

void print_rows(const wedge::RunReport& report, const wedge::Query& query,
                const wedge::Database& db) {
  std::string line;
  const std::size_t width = query.head.size();
  if (width == 0) return;
  for (const wedge::Codes& chunk : report.result.rows) {
    for (std::size_t i = 0; i < chunk.size(); ++i) {
      line += std::to_string(db.decode(chunk[i]));
      line += (i + 1) % width == 0 ? '\n' : '\t';
      if (line.size() > 1 << 16) {
        std::cout << line;
        line.clear();
      }
    }
  }
  std::cout << line;
}

void print_plan(const wedge::RunReport& report) {
  std::fprintf(stderr, "query        %s\n", report.acyclic ? "acyclic" : "cyclic");
  std::fprintf(stderr, "size bound   %.3g\n", report.size_bound);
  std::fprintf(stderr, "multiway     %s  (estimate %.3g s)\n", report.multiway_plan.c_str(),
               report.multiway_cost * 1e-9);
  std::fprintf(stderr, "hash         %s  (estimate %.3g s)\n", report.hash_plan.c_str(),
               report.hash_cost * 1e-9);
  std::fprintf(stderr, "executed     %s%s\n", report.used_multiway ? "multiway" : "hash",
               report.abandoned_hash ? ", after hash joins hit their work limit" : "");
  std::fprintf(stderr, "work         %llu\n", static_cast<unsigned long long>(report.result.work));
  std::fprintf(stderr, "prepare      %.6f s\n", report.prepare_seconds);
  std::fprintf(stderr, "join         %.6f s\n", report.join_seconds);
}

}  // namespace

int main(int argc, char** argv) {
  try {
    const Arguments args = parse_arguments(argc, argv);
    if (args.help) {
      std::cout << kUsage;
      return 0;
    }
    const wedge::Query query = wedge::parse_query(args.query);
    wedge::DatabaseBuilder builder;
    for (const auto& [name, path] : args.relations) builder.add_file(name, path);
    const wedge::Database db = builder.build();
    wedge::RunReport report;
    for (unsigned i = 0; i < args.repeat; ++i) {
      report = wedge::run(query, db, args.run);
      if (args.explain) print_plan(report);
    }
    if (args.run.count_only) {
      std::cout << report.result.count << '\n';
    } else {
      print_rows(report, query, db);
    }
    std::cout.flush();
    if (!std::cout) throw std::runtime_error("cannot write to standard output");
    return 0;
  } catch (const Usage& error) {
    std::cerr << "wedge: " << error.what() << "\n\n" << kUsage;
    return 2;
  } catch (const std::exception& error) {
    std::cerr << "wedge: " << error.what() << '\n';
    return 1;
  }
}
