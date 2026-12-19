#pragma once

namespace scrydantic {

/// Coercion options for decode() beyond strict JSON rules (all off by default).
struct DecodeOptions {
  /// Accept a JSON string whose whole text (no whitespace) is `true`, `false`, or a
  /// JSON number where a bool or number is required.
  bool coerce_scalars{};
  /// Accept a JSON string containing a JSON array/object where one is required
  /// (counts toward max_json_depth).
  bool coerce_structures{};
};

} // namespace scrydantic
