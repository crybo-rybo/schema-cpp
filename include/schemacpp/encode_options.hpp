#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

namespace schemacpp {

/// How the `Json`, `JsonObject` and `JsonArray` values inside a value are written.
/// Each is checked first, whichever spelling is chosen.
enum class JsonSpelling : std::uint8_t {
  /// As its author wrote it, without the whitespace between tokens. An embedded
  /// schema keeps the order of its properties.
  compact,
  /// Sorted keys, the last of repeated keys alone, and one spelling for each number
  /// and string, so that equal documents are equal bytes.
  canonical,
  /// Byte for byte.
  verbatim,
};

/// How encode() and encode_into() write a value.
struct EncodeOptions {
  JsonSpelling json{JsonSpelling::compact};
  /// Break lines, and indent each level by this many spaces. Embedded `Json` is laid
  /// out with the rest, so `verbatim` then keeps all but its whitespace.
  std::optional<std::size_t> indent{};
  /// Check constraints and validators first, as validate() does.
  bool validate{};
};

} // namespace schemacpp
