#pragma once

// Included first by every src/json/ .cpp to enforce C++23 without -freflection.
// Allowed includes: stdlib, json/*.hpp, <schemacpp/{error,json,detail/json_text}.hpp>
// (checked by scripts/lint.sh).

#if defined(__cpp_impl_reflection)
#error                                                                                 \
    "schemacpp's src/json/ is C++23 without reflection; compile it without -freflection"
#endif
