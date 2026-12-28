#include "wedge/query.h"

#include <algorithm>
#include <charconv>

#include "wedge/types.h"

namespace wedge {
namespace {

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_name_start(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

class Parser {
 public:
  explicit Parser(std::string_view text) : text_(text) {}

  Query parse() {
    name();
    expect("(");
    std::vector<std::pair<std::string, std::size_t>> head;
    const bool all_variables = accept("*");
    if (!all_variables) {
      do {
        skip_space();
        const std::size_t at = pos_;
        head.emplace_back(name(), at);
      } while (accept(","));
    }
    expect(")");
    expect(":-");
    do {
      item();
    } while (accept(","));
    accept(".");
    skip_space();
    if (pos_ != text_.size()) fail("unexpected text after the query", pos_);
    if (query_.atoms.empty()) fail("the query has no relations", pos_);

    // Filters may be written before the atom that binds their variables, so
    // they can only be resolved once everything has been read.
    for (const auto& f : filters_) {
      const LessThan filter{bound(f.smaller, f.at), bound(f.larger, f.at)};
      if (filter.smaller == filter.larger) fail("a variable is never less than itself", f.at);
      query_.filters.push_back(filter);
    }
    if (all_variables) {
      for (int v = 0; v < static_cast<int>(query_.variables.size()); ++v) query_.head.push_back(v);
    } else {
      for (const auto& [variable, at] : head) query_.head.push_back(bound(variable, at));
    }
    return std::move(query_);
  }

 private:
  struct PendingFilter {
    std::string smaller;
    std::string larger;
    std::size_t at;
  };

  [[noreturn]] void fail(const std::string& message, std::size_t at) const {
    throw QueryError("query offset " + std::to_string(at) + ": " + message);
  }

  void skip_space() {
    while (pos_ < text_.size() && is_space(text_[pos_])) ++pos_;
  }

  bool accept(std::string_view token) {
    skip_space();
    if (!text_.substr(pos_).starts_with(token)) return false;
    pos_ += token.size();
    return true;
  }

  void expect(std::string_view token) {
    if (!accept(token)) fail("expected '" + std::string(token) + "'", pos_);
  }

  std::string name() {
    skip_space();
    const std::size_t begin = pos_;
    if (pos_ == text_.size() || !is_name_start(text_[pos_])) fail("expected a name", pos_);
    while (pos_ < text_.size() && (is_name_start(text_[pos_]) || is_digit(text_[pos_]))) ++pos_;
    return std::string(text_.substr(begin, pos_ - begin));
  }

  void item() {
    skip_space();
    const std::size_t at = pos_;
    std::string first = name();
    if (accept("<")) {
      filters_.push_back({std::move(first), name(), at});
      return;
    }
    expect("(");
    Atom atom{std::move(first), {}};
    do {
      atom.terms.push_back(term());
    } while (accept(","));
    expect(")");
    if (query_.atoms.size() == kMaxAtoms) fail("too many relations in one query", at);
    query_.atoms.push_back(std::move(atom));
  }

  Term term() {
    skip_space();
    if (pos_ < text_.size() && (is_digit(text_[pos_]) || text_[pos_] == '-')) {
      Term constant{.is_constant = true};
      const char* begin = text_.data() + pos_;
      const auto [end, error] =
          std::from_chars(begin, text_.data() + text_.size(), constant.constant);
      if (error != std::errc{}) fail("expected a 64-bit integer", pos_);
      pos_ += static_cast<std::size_t>(end - begin);
      return constant;
    }
    const std::size_t at = pos_;
    const std::string variable = name();
    auto& variables = query_.variables;
    auto it = std::find(variables.begin(), variables.end(), variable);
    if (it == variables.end()) {
      if (variables.size() == kMaxVariables) fail("too many variables in one query", at);
      it = variables.insert(variables.end(), variable);
    }
    return {.variable = static_cast<int>(it - variables.begin())};
  }

  int bound(const std::string& variable, std::size_t at) const {
    const auto& variables = query_.variables;
    const auto it = std::find(variables.begin(), variables.end(), variable);
    if (it == variables.end()) fail("'" + variable + "' does not appear in any relation", at);
    return static_cast<int>(it - variables.begin());
  }

  std::string_view text_;
  std::size_t pos_ = 0;
  Query query_;
  std::vector<PendingFilter> filters_;
};

}  // namespace

Query parse_query(std::string_view text) { return Parser(text).parse(); }

std::string to_string(const Query& query) {
  std::string out = "Q(";
  for (std::size_t i = 0; i < query.head.size(); ++i) {
    if (i > 0) out += ", ";
    out += query.variables[query.head[i]];
  }
  out += ") :- ";
  for (std::size_t i = 0; i < query.atoms.size(); ++i) {
    if (i > 0) out += ", ";
    out += query.atoms[i].relation + "(";
    for (std::size_t j = 0; j < query.atoms[i].terms.size(); ++j) {
      if (j > 0) out += ", ";
      const Term& term = query.atoms[i].terms[j];
      out += term.is_constant ? std::to_string(term.constant) : query.variables[term.variable];
    }
    out += ")";
  }
  for (const LessThan& f : query.filters) {
    out += ", " + query.variables[f.smaller] + " < " + query.variables[f.larger];
  }
  return out + ".";
}

}  // namespace wedge
