#pragma once

#include <scrydantic/codec.hpp>
#include <string>
#include <string_view>
#include <utility>

// An existing application type. Scrydantic cannot construct or reflect
// its representation directly.
namespace catalog {

class Id {
public:
  static Id load(std::string text) { return Id{std::move(text)}; }
  [[nodiscard]] const std::string& text() const { return text_; }
  bool operator==(const Id&) const = default;

private:
  explicit Id(std::string text) : text_{std::move(text)} {}
  std::string text_;
};

struct[[= scrydantic::transparent]] IdText {
  [[
    = scrydantic::length{.min = 4, .max = 12},
    = scrydantic::format{"catalog-id"}
  ]] std::string text;
};

} // namespace catalog

template <> struct scrydantic::adapter<catalog::Id> {
  using wire_type = catalog::IdText;

  static scrydantic::Result<catalog::Id> from_wire(wire_type wire) {
    if (!wire.text.starts_with("id-")) {
      return scrydantic::fail("must start with id-", "invalid catalog prefix");
    }
    return catalog::Id::load(std::move(wire.text));
  }

  static scrydantic::Result<wire_type> to_wire(const catalog::Id& value) {
    if (value.text() == "id-hidden") {
      return scrydantic::fail("cannot be exported", "private row in the catalog");
    }
    return wire_type{value.text()};
  }
};

namespace catalog {
// These functions are defined in different translation units.
scrydantic::Result<Id> read_id(std::string_view text);
scrydantic::Result<scrydantic::Json> write_id(const Id& id);
} // namespace catalog
