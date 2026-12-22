# schema-cpp: C++26 reflection to JSON Schema, a strict JSON codec, and
# reflected tools. It builds on its own or as a subdirectory of another project.
# The library depends on nothing but the C++ standard library; scripts/lint.sh
# holds every header and source to that boundary. Only the tests fetch a
# third-party library (Catch2).
cmake_minimum_required(VERSION 3.30)

# include/schemacpp/version.hpp is the one place that sets the version.
file(
  STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/include/schemacpp/version.hpp"
  SCHEMACPP_VERSION_LINES
  REGEX "^#define SCHEMACPP_VERSION_(MAJOR|MINOR|PATCH) [0-9]+$"
)
foreach(SCHEMACPP_COMPONENT IN ITEMS MAJOR MINOR PATCH)
  set(SCHEMACPP_MATCHED "${SCHEMACPP_VERSION_LINES}")
  list(FILTER SCHEMACPP_MATCHED INCLUDE REGEX "_${SCHEMACPP_COMPONENT} ")
  list(LENGTH SCHEMACPP_MATCHED SCHEMACPP_MATCH_COUNT)
  if(NOT SCHEMACPP_MATCH_COUNT EQUAL 1)
    message(
      FATAL_ERROR
      "include/schemacpp/version.hpp must define SCHEMACPP_VERSION_${SCHEMACPP_COMPONENT} "
      "exactly once, as a decimal integer"
    )
  endif()
  string(
    REGEX REPLACE "^.* ([0-9]+)$" "\\1"
    "SCHEMACPP_VERSION_${SCHEMACPP_COMPONENT}" "${SCHEMACPP_MATCHED}"
  )
endforeach()

project(
  schema-cpp
  VERSION "${SCHEMACPP_VERSION_MAJOR}.${SCHEMACPP_VERSION_MINOR}.${SCHEMACPP_VERSION_PATCH}"
  HOMEPAGE_URL "https://github.com/crybo-rybo/schema-cpp"
  DESCRIPTION "Pydantic-style JSON serialization, strict data validation, compile-time JSON Schema, and LLM/MCP tool calling for C++26 (P2996 reflection)"
  LANGUAGES CXX
)

# schema-cpp uses no C++ modules, so dependency scanning stays off, and its own
# targets compile as standard C++ (-std=c++26, not -std=gnu++26).
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_CXX_EXTENSIONS OFF)

include(CMakePackageConfigHelpers)
include(GNUInstallDirs)

option(SCHEMACPP_BUILD_TESTS "Build schema-cpp's tests" ${PROJECT_IS_TOP_LEVEL})
option(
  SCHEMACPP_BUILD_EXAMPLES
  "Compile schema-cpp's examples"
  ${PROJECT_IS_TOP_LEVEL}
)
option(
  SCHEMACPP_BUILD_BENCHMARKS
  "Build schema-cpp's benchmarks (needs SCHEMACPP_BUILD_TESTS)"
  OFF
)
option(
  SCHEMACPP_BUILD_COMPILE_FAIL_TESTS
  "Run compile-fail syntax checks (needs SCHEMACPP_BUILD_TESTS)"
  OFF
)
option(
  SCHEMACPP_WARNINGS_AS_ERRORS
  "Treat compiler warnings as errors"
  ${PROJECT_IS_TOP_LEVEL}
)
option(
  SCHEMACPP_COVERAGE
  "Instrument schema-cpp's own targets for gcov (scripts/coverage.sh)"
  OFF
)
option(SCHEMACPP_INSTALL "Generate schema-cpp's install rules" ON)
if(SCHEMACPP_BUILD_BENCHMARKS AND NOT SCHEMACPP_BUILD_TESTS)
  message(WARNING "SCHEMACPP_BUILD_BENCHMARKS needs SCHEMACPP_BUILD_TESTS; no benchmarks will be built")
endif()
set(
  SCHEMACPP_SANITIZER
  "none"
  CACHE STRING
  "Sanitizer mode: none, address-undefined, or thread"
)
set_property(
  CACHE SCHEMACPP_SANITIZER
  PROPERTY STRINGS none address-undefined thread
)

# The reflected codec uses C++26 reflection (P2996), which only GCC 16+ compiles.
# GCC 16.2 is the oldest release that CI tests. GCC 16.1 has reflection bugs
# that 16.2 fixes, and 16.0.x versions are development snapshots.
if(
  NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU"
  OR CMAKE_CXX_COMPILER_VERSION VERSION_LESS 16.2
)
  message(
    FATAL_ERROR
    "schema-cpp requires GCC 16.2 or newer (C++26 reflection), but the C++ "
    "compiler is ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} "
    "(${CMAKE_CXX_COMPILER}). Configure a fresh build directory with CXX set "
    "to GCC 16.2 or newer, or with "
    "-DCMAKE_CXX_COMPILER."
  )
endif()

include(cmake/SchemaCppProjectOptions.cmake)

# The JSON core: the strict parser, the canonical writer, and JsonView. It is
# compiled as C++23 without -freflection, so plain clang-tidy can analyze it
# (scripts/lint.sh) and a C++23 consumer that does not enable reflection can
# link it. src/json/core.hpp states its include boundary.
add_library(
  schemacpp_json
  STATIC
    src/json/document.cpp
    src/json/error.cpp
    src/json/number.cpp
    src/json/text.cpp
    src/json/view.cpp
)
add_library(schema-cpp::json ALIAS schemacpp_json)
add_library(schemacpp::json ALIAS schemacpp_json)
target_compile_features(schemacpp_json PUBLIC cxx_std_23)
# In C++23 mode GCC rejects a reflection operator outright but accepts a P3394
# annotation with only a -Wc++26-extensions warning, so that warning is an error
# for the core even when SCHEMACPP_WARNINGS_AS_ERRORS is off.
target_compile_options(schemacpp_json PRIVATE -Werror=c++26-extensions)
# One section for each function and object, so a consumer that links with
# -Wl,--gc-sections keeps only the parts of the core it calls: a program that
# only checks text with is_valid_json() need not carry the parser and the
# writer, which share a source file with it.
target_compile_options(schemacpp_json PRIVATE -ffunction-sections -fdata-sections)
set_target_properties(
  schemacpp_json
  PROPERTIES EXPORT_NAME json POSITION_INDEPENDENT_CODE ON
)
target_include_directories(
  schemacpp_json
  PUBLIC
    "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
  PRIVATE
    "${PROJECT_SOURCE_DIR}/src"
)
target_link_libraries(
  schemacpp_json
  PRIVATE "$<BUILD_INTERFACE:schemacpp_project_options>"
)
set(
  SCHEMACPP_JSON_PUBLIC_HEADERS
  include/schemacpp/detail/json_bytes.hpp
  include/schemacpp/detail/json_compact.hpp
  include/schemacpp/detail/json_number.hpp
  include/schemacpp/detail/json_text.hpp
  include/schemacpp/detail/json_utf.hpp
  include/schemacpp/detail/json_value.hpp
  include/schemacpp/error.hpp
  include/schemacpp/json.hpp
  include/schemacpp/version.hpp
)
target_sources(
  schemacpp_json
  PUBLIC
    FILE_SET schemacpp_json_headers
    TYPE HEADERS
    BASE_DIRS "${PROJECT_SOURCE_DIR}/include"
    FILES ${SCHEMACPP_JSON_PUBLIC_HEADERS}
)

# The reflected codec, schema generator, and tool binding: header-only C++26
# with reflection on top of the JSON core, so its consumers compile as C++26 with
# -freflection too.
add_library(schemacpp INTERFACE)
add_library(schema-cpp::schema-cpp ALIAS schemacpp)
add_library(schemacpp::schemacpp ALIAS schemacpp)
set_target_properties(schemacpp PROPERTIES EXPORT_NAME schemacpp)
target_compile_features(schemacpp INTERFACE cxx_std_26)
target_compile_options(schemacpp INTERFACE -freflection)
target_link_libraries(schemacpp INTERFACE schemacpp::json)

set(
  SCHEMACPP_PUBLIC_HEADERS
  include/schemacpp/annotations.hpp
  include/schemacpp/bound_tool.hpp
  include/schemacpp/codec.hpp
  include/schemacpp/decode_options.hpp
  include/schemacpp/diagnostics.hpp
  include/schemacpp/detail/annotation_rules.hpp
  include/schemacpp/detail/binding.hpp
  include/schemacpp/detail/checks.hpp
  include/schemacpp/detail/constraints.hpp
  include/schemacpp/detail/decode.hpp
  include/schemacpp/detail/defaults.hpp
  include/schemacpp/detail/encode.hpp
  include/schemacpp/detail/failure.hpp
  include/schemacpp/detail/json_string.hpp
  include/schemacpp/detail/keywords.hpp
  include/schemacpp/detail/meta.hpp
  include/schemacpp/detail/model.hpp
  include/schemacpp/detail/patch.hpp
  include/schemacpp/detail/schema.hpp
  include/schemacpp/detail/strict.hpp
  include/schemacpp/detail/tools.hpp
  include/schemacpp/detail/validate.hpp
  include/schemacpp/encode_options.hpp
  include/schemacpp/field_descriptor.hpp
  include/schemacpp/schemacpp.hpp
  include/schemacpp/tools.hpp
)
target_sources(
  schemacpp
  INTERFACE
    FILE_SET schemacpp_headers
    TYPE HEADERS
    BASE_DIRS "${PROJECT_SOURCE_DIR}/include"
    FILES ${SCHEMACPP_PUBLIC_HEADERS}
)

# CTest is enabled here when schema-cpp is the top-level project; a parent
# project that builds schema-cpp's tests enables CTest itself.
if(SCHEMACPP_BUILD_TESTS)
  if(PROJECT_IS_TOP_LEVEL)
    include(CTest)
  endif()
  add_subdirectory(tests)
endif()

if(SCHEMACPP_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()

if(NOT SCHEMACPP_INSTALL)
  return()
endif()

install(
  TARGETS schemacpp_json
  EXPORT schemacppTargets
  FILE_SET schemacpp_json_headers
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
)
install(
  TARGETS schemacpp
  EXPORT schemacppTargets
  FILE_SET schemacpp_headers
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
)
install(
  EXPORT schemacppTargets
  FILE schemacppTargets.cmake
  NAMESPACE schemacpp::
  DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/schemacpp"
)

# Both package names share one export so consumers can use either spelling
# in the same build, including dependencies that still use schemacpp.
foreach(package_name IN ITEMS schema-cpp schemacpp)
  set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/${package_name}")
  configure_package_config_file(
    cmake/schema-cppConfig.cmake.in
    "${PROJECT_BINARY_DIR}/${package_name}Config.cmake"
    INSTALL_DESTINATION "${package_dir}"
  )
  # Before 1.0, a minor release may break the API.
  write_basic_package_version_file(
    "${PROJECT_BINARY_DIR}/${package_name}ConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}"
    COMPATIBILITY SameMinorVersion
  )
  install(
    FILES
      "${PROJECT_BINARY_DIR}/${package_name}Config.cmake"
      "${PROJECT_BINARY_DIR}/${package_name}ConfigVersion.cmake"
    DESTINATION "${package_dir}"
  )
endforeach()

install(
  FILES LICENSE
  DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/doc/schema-cpp"
)
