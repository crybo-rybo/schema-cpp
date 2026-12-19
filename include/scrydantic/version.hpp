#pragma once

/// Release version macros; CMakeLists.txt parses the three component macros via regex.

#define SCRYDANTIC_VERSION_MAJOR 0
#define SCRYDANTIC_VERSION_MINOR 7
#define SCRYDANTIC_VERSION_PATCH 0

/// The version as one integer: major * 10000 + minor * 100 + patch.
#define SCRYDANTIC_VERSION                                                             \
  ((SCRYDANTIC_VERSION_MAJOR * 10000) + (SCRYDANTIC_VERSION_MINOR * 100) +             \
   SCRYDANTIC_VERSION_PATCH)

#define SCRYDANTIC_DETAIL_STRINGIFY_IMPL(x) #x
#define SCRYDANTIC_DETAIL_STRINGIFY(x) SCRYDANTIC_DETAIL_STRINGIFY_IMPL(x)

/// The version as a string literal, such as "0.7.0".
#define SCRYDANTIC_VERSION_STRING                                                      \
  SCRYDANTIC_DETAIL_STRINGIFY(SCRYDANTIC_VERSION_MAJOR)                                \
  "." SCRYDANTIC_DETAIL_STRINGIFY(                                                     \
      SCRYDANTIC_VERSION_MINOR) "." SCRYDANTIC_DETAIL_STRINGIFY(SCRYDANTIC_VERSION_PATCH)
