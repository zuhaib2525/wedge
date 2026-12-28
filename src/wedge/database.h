#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "wedge/types.h"

namespace wedge {

struct Table {
  std::vector<Codes> columns;
  std::vector<std::size_t> distinct;  // per column
  std::size_t rows = 0;
};

// Immutable once built, so any number of queries can read it concurrently.
class Database {
 public:
  const Table& table(const std::string& name) const;
  std::optional<Code> encode(std::int64_t value) const;
  std::int64_t decode(Code code) const { return dictionary_[code]; }
  std::size_t domain_size() const { return dictionary_.size(); }

 private:
  friend class DatabaseBuilder;
  std::map<std::string, Table> tables_;
  std::vector<std::int64_t> dictionary_;
};

class DatabaseBuilder {
 public:
  // `values` is row-major and its size must be a multiple of `arity`.
  void add(std::string name, std::size_t arity, std::vector<std::int64_t> values);

  // Reads whitespace- or comma-separated integers, one row per line. Blank
  // lines and lines starting with '#' or '%' are skipped, and so is a
  // non-numeric first line, which is taken to be a header.
  void add_file(std::string name, const std::filesystem::path& path);

  // Leaves the builder empty.
  Database build();

 private:
  struct Raw {
    std::size_t arity;
    std::vector<std::int64_t> values;
  };
  std::map<std::string, Raw> raw_;
};

// Exposed separately so that the text format can be fuzzed without touching disk.
struct ParsedRows {
  std::size_t arity = 0;
  std::vector<std::int64_t> values;
};
ParsedRows parse_rows(std::string_view text);

std::size_t count_distinct(CodeSpan column, std::size_t domain_size);

}  // namespace wedge
