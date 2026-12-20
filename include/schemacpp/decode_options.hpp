#pragma once

#include <functional>
#include <schemacpp/error.hpp>

namespace schemacpp {

/// Called synchronously for each default_on_error fallback. The error is valid
/// only during the call.
using RecoveryHandler = std::function_ref<void(const Error&)>;

/// Opt-in policies for decode() and bound tool arguments.
struct DecodeOptions {
  /// Accept a JSON string whose whole text (no whitespace) is `true`, `false`, or a
  /// JSON number where a bool or number is required.
  bool coerce_scalars{};
  /// Accept a JSON string containing a JSON array/object where one is required
  /// (counts toward max_json_depth).
  bool coerce_structures{};
  /// Validate model initializers used for missing or recovered members.
  bool validate_defaults{};
  /// Reject duplicate object keys in text, parsed views and coerced structures.
  bool reject_duplicate_keys{};
  /// Write decoded `Json` values in canonical form instead of preserving source text.
  bool canonicalize_json{};
  /// Require every declared wire member of every decoded object to be explicitly
  /// present in JSON, even when C++ defaults or skip_null exist.
  bool require_all_members{};
};

} // namespace schemacpp
