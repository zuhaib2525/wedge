#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace wedge {

// Position of a value in the database dictionary. The dictionary is sorted, so
// comparing codes is the same as comparing the original integers.
using Code = std::uint32_t;

using Codes = std::vector<Code>;
using CodeSpan = std::span<const Code>;

class QueryError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

class LoadError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

}  // namespace wedge
