#include "wedge/database.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <limits>

namespace wedge {
namespace {

bool is_separator(char c) { return c == ' ' || c == '\t' || c == ',' || c == '\r'; }

// Returns false when the line holds something other than integers.
bool parse_line(std::string_view line, std::vector<std::int64_t>& out) {
  const char* p = line.data();
  const char* const end = p + line.size();
  while (true) {
    while (p != end && is_separator(*p)) ++p;
    if (p == end) return true;
    std::int64_t value = 0;
    const auto [next, error] = std::from_chars(p, end, value);
    if (error != std::errc{} || (next != end && !is_separator(*next))) return false;
    out.push_back(value);
    p = next;
  }
}

}  // namespace

ParsedRows parse_rows(std::string_view text) {
  ParsedRows result;
  std::size_t line_number = 0;
  while (!text.empty()) {
    const std::size_t newline = text.find('\n');
    const std::string_view line = text.substr(0, newline);
    text = newline == std::string_view::npos ? std::string_view{} : text.substr(newline + 1);
    ++line_number;
    if (line.starts_with('#') || line.starts_with('%')) continue;

    const std::size_t before = result.values.size();
    if (!parse_line(line, result.values)) {
      result.values.resize(before);
      if (line_number == 1) continue;
      throw LoadError("line " + std::to_string(line_number) + ": expected 64-bit integers");
    }
    const std::size_t fields = result.values.size() - before;
    if (fields == 0) continue;
    if (result.arity == 0) result.arity = fields;
    if (fields != result.arity) {
      throw LoadError("line " + std::to_string(line_number) + ": expected " +
                      std::to_string(result.arity) + " columns, found " + std::to_string(fields));
    }
  }
  return result;
}

std::size_t count_distinct(CodeSpan column, std::size_t domain_size) {
  std::vector<bool> seen(domain_size);
  std::size_t distinct = 0;
  for (const Code code : column) {
    if (seen[code]) continue;
    seen[code] = true;
    ++distinct;
  }
  return distinct;
}

const Table& Database::table(const std::string& name) const {
  const auto it = tables_.find(name);
  if (it == tables_.end()) throw QueryError("unknown relation '" + name + "'");
  return it->second;
}

std::optional<Code> Database::encode(std::int64_t value) const {
  const auto it = std::lower_bound(dictionary_.begin(), dictionary_.end(), value);
  if (it == dictionary_.end() || *it != value) return std::nullopt;
  return static_cast<Code>(it - dictionary_.begin());
}

void DatabaseBuilder::add(std::string name, std::size_t arity, std::vector<std::int64_t> values) {
  if (arity == 0 || values.size() % arity != 0) {
    throw LoadError("relation '" + name + "': value count is not a multiple of its arity");
  }
  // Tries address rows with 32-bit offsets.
  if (values.size() / arity >= std::numeric_limits<std::uint32_t>::max()) {
    throw LoadError("relation '" + name + "': more than 2^32 - 2 rows");
  }
  const auto [it, inserted] = raw_.try_emplace(std::move(name), Raw{arity, std::move(values)});
  if (!inserted) throw LoadError("relation '" + it->first + "' was added twice");
}

void DatabaseBuilder::add_file(std::string name, const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) throw LoadError("cannot open " + path.string());
  std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
  if (file.bad()) throw LoadError("cannot read " + path.string());
  ParsedRows rows;
  try {
    rows = parse_rows(text);
  } catch (const LoadError& error) {
    throw LoadError(path.string() + ", " + error.what());
  }
  if (rows.arity == 0) throw LoadError(path.string() + ": no rows, so the arity is unknown");
  add(std::move(name), rows.arity, std::move(rows.values));
}

Database DatabaseBuilder::build() {
  Database db;
  auto& dictionary = db.dictionary_;
  for (const auto& [name, raw] : raw_) {
    dictionary.insert(dictionary.end(), raw.values.begin(), raw.values.end());
    std::sort(dictionary.begin(), dictionary.end());
    dictionary.erase(std::unique(dictionary.begin(), dictionary.end()), dictionary.end());
  }
  if (dictionary.size() >= std::numeric_limits<Code>::max()) {
    throw LoadError("more than 2^32 - 2 distinct values");
  }

  for (auto& [name, raw] : raw_) {
    Table table;
    table.rows = raw.values.size() / raw.arity;
    table.columns.assign(raw.arity, Codes(table.rows));
    for (std::size_t i = 0; i < raw.values.size(); ++i) {
      const auto it = std::lower_bound(dictionary.begin(), dictionary.end(), raw.values[i]);
      table.columns[i % raw.arity][i / raw.arity] = static_cast<Code>(it - dictionary.begin());
    }
    for (const Codes& column : table.columns) {
      table.distinct.push_back(count_distinct(column, dictionary.size()));
    }
    db.tables_.emplace(name, std::move(table));
    raw.values = {};
  }
  raw_.clear();
  return db;
}

}  // namespace wedge
