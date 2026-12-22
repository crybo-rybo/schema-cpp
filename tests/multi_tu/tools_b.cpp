#include "domain.hpp"
#include "inventory.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace inventory_tools {
[[= schemacpp::tool{"Only unit B declares this tool"}]] inline std::string only_b() {
  return "b";
}
} // namespace inventory_tools

namespace echo_tools {
[[ = schemacpp::tool{"Count"}, = schemacpp::title{"Count"} ]] void count();
[[= schemacpp::tool{"Echo a quantity"}]] std::int32_t echo(std::int32_t quantity);
std::int32_t twice(std::int32_t quantity);
[[= schemacpp::tool{"Echo a capped count"}]] std::int32_t
    capped([[= schemacpp::range{.max = 99}]] std::int32_t count);
[[= schemacpp::tool{"Echo a padded count"}]] std::int32_t padded(std::int32_t count,
                                                                 std::int32_t pad);
} // namespace echo_tools

std::vector<schemacpp::BoundTool<>> bind_inventory_from_b() {
  return schemacpp::bind<^^inventory_tools>();
}

std::vector<schemacpp::BoundTool<>> bind_echo_from_b() {
  return schemacpp::bind<^^echo_tools::echo>();
}

std::vector<schemacpp::BoundTool<>> bind_capped_from_b() {
  return schemacpp::bind<^^echo_tools::capped>();
}

std::vector<schemacpp::BoundTool<>> bind_compact_from_b() {
  return schemacpp::bind<^^echo_tools::capped, schemacpp::SchemaMode::compact>();
}

std::vector<schemacpp::BoundTool<>> bind_padded_from_b() {
  return schemacpp::bind<^^echo_tools::padded>();
}

HandBound twice_from_b(const std::string_view arguments) {
  using Arguments = schemacpp::arguments_t<^^echo_tools::twice>;
  HandBound bound{.schema = schemacpp::input_schema_v<Arguments>};
  if (auto decoded = schemacpp::decode<Arguments>(arguments)) {
    bound.result = schemacpp::apply<^^echo_tools::twice>(std::move(*decoded));
  }
  return bound;
}

HandBound wrapped_twice_from_b(const std::string_view arguments) {
  return bind_by_hand<^^echo_tools::twice>(arguments);
}

HandBound wrapped_capped_from_b(const std::string_view arguments) {
  return bind_by_hand<^^echo_tools::capped>(arguments);
}

HandBound wrapped_padded_from_b(const std::string_view arguments) {
  return bind_by_hand<^^echo_tools::padded>(arguments);
}

std::vector<schemacpp::BoundTool<>> bind_catalog_from_b() {
  return schemacpp::bind<^^echo_tools::count>();
}

schemacpp::Result<schemacpp::Json> catalog::write_id(const Id& id) {
  static_assert(schemacpp::schema_v<Id> == schemacpp::schema_v<IdText>);
  return schemacpp::encode(id, {.validate = true});
}
