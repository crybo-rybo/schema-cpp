#pragma once

/// Release version macros; CMakeLists.txt parses the three component macros via regex.

#define SCHEMACPP_VERSION_MAJOR 0
#define SCHEMACPP_VERSION_MINOR 12
#define SCHEMACPP_VERSION_PATCH 0

/// The version as one integer: major * 10000 + minor * 100 + patch.
#define SCHEMACPP_VERSION                                                              \
  ((SCHEMACPP_VERSION_MAJOR * 10000) + (SCHEMACPP_VERSION_MINOR * 100) +               \
   SCHEMACPP_VERSION_PATCH)

#define SCHEMACPP_DETAIL_STRINGIFY_IMPL(x) #x
#define SCHEMACPP_DETAIL_STRINGIFY(x) SCHEMACPP_DETAIL_STRINGIFY_IMPL(x)

/// The version as a string literal, such as "0.12.0".
#define SCHEMACPP_VERSION_STRING                                                       \
  SCHEMACPP_DETAIL_STRINGIFY(SCHEMACPP_VERSION_MAJOR)                                  \
  "." SCHEMACPP_DETAIL_STRINGIFY(                                                      \
      SCHEMACPP_VERSION_MINOR) "." SCHEMACPP_DETAIL_STRINGIFY(SCHEMACPP_VERSION_PATCH)
