// EXPECT: that share the JSON kind array
#include <scrydantic/codec.hpp>
#include <set>
#include <utility>
#include <variant>

using Ambiguous = std::variant<std::set<int>, std::pair<int, int>>;
static_assert(!scrydantic::schema_v<Ambiguous>.empty());
