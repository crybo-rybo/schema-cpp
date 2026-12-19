#pragma once

#include <string_view>

namespace scrydantic {

/// Reflected field of an object type (`scrydantic::fields_v`); views point at static
/// storage.
struct FieldDescriptor {
  std::string_view key{};
  std::string_view description{};
  bool required{};
  /// Generated JSON Schema for this field, or empty if the parent type has no schema.
  std::string_view schema{};
};

} // namespace scrydantic
