#pragma once

#include <schemacpp/codec.hpp>
#include <string>
#include <string_view>
#include <utility>

// An existing application type. schemacpp cannot construct or reflect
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

struct[[= schemacpp::transparent]] IdText {
  [[
    = schemacpp::length{.min = 4, .max = 12}, = schemacpp::format{"catalog-id"}
  ]] std::string text;
};

} // namespace catalog

template <> struct schemacpp::adapter<catalog::Id> {
  using wire_type = catalog::IdText;

  static schemacpp::Result<catalog::Id> from_wire(wire_type wire) {
    if (!wire.text.starts_with("id-")) {
      return schemacpp::fail("must start with id-", "invalid catalog prefix");
    }
    return catalog::Id::load(std::move(wire.text));
  }

  static schemacpp::Result<wire_type> to_wire(const catalog::Id& value) {
    if (value.text() == "id-hidden") {
      return schemacpp::fail("cannot be exported", "private row in the catalog");
    }
    return wire_type{value.text()};
  }
};

namespace catalog {
// These functions are defined in different translation units.
schemacpp::Result<Id> read_id(std::string_view text);
schemacpp::Result<schemacpp::Json> write_id(const Id& id);
} // namespace catalog
