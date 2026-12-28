#include <cstdint>
#include <cstdlib>
#include <string_view>

#include "wedge/database.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  try {
    const wedge::ParsedRows rows = wedge::parse_rows({reinterpret_cast<const char*>(data), size});
    if (rows.arity == 0 ? !rows.values.empty() : rows.values.size() % rows.arity != 0) {
      std::abort();
    }
  } catch (const wedge::LoadError&) {
  }
  return 0;
}
