#pragma once

#include <functional>
#include <scrydantic/error.hpp>
#include <span>

namespace scrydantic {

/// Called synchronously for each default_on_error fallback. The span lasts for the
/// call.
using RecoveryHandler = std::function_ref<void(std::span<const Issue>)>;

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
