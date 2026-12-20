# Tests are labelled by what they cover, so `ctest -L <label>` runs one group:
# json (the C++23 core), reflection (codec, schemas, tool binding), fuzz (the
# corpus replay), multi-tu, compile-fail, and example.

include(FetchContent)
FetchContent_Declare(
  Catch2
  GIT_REPOSITORY https://github.com/catchorg/Catch2.git
  GIT_TAG 317ac1ed4c0bb6e6b91eafc817e05c488feffcb3
  SYSTEM
  EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(Catch2)
foreach(SCRYDANTIC_CATCH_TARGET IN ITEMS Catch2 Catch2WithMain)
  target_compile_features("${SCRYDANTIC_CATCH_TARGET}" PRIVATE cxx_std_23)
endforeach()
list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")
include(Catch)

# Every public header must compile on its own, so each one becomes a lone
# translation unit that includes nothing else, on an object target of its own
# per library: the JSON core's headers as C++23, the rest as C++26.
file(MAKE_DIRECTORY "${PROJECT_BINARY_DIR}/generated/header_checks")
function(scrydantic_add_header_checks TARGET LIBRARY)
  add_library("${TARGET}" OBJECT)
  # Keep one translation unit per header even in a unity build.
  set_target_properties("${TARGET}" PROPERTIES UNITY_BUILD OFF)
  target_link_libraries("${TARGET}" PRIVATE "${LIBRARY}" scrydantic_project_options)
  foreach(SCRYDANTIC_HEADER IN LISTS ARGN)
    string(REGEX REPLACE "^include/" "" SCRYDANTIC_HEADER_INCLUDE "${SCRYDANTIC_HEADER}")
    string(MAKE_C_IDENTIFIER "${SCRYDANTIC_HEADER_INCLUDE}" SCRYDANTIC_HEADER_ID)
    set(
      SCRYDANTIC_HEADER_CHECK_SOURCE
      "${PROJECT_BINARY_DIR}/generated/header_checks/${SCRYDANTIC_HEADER_ID}.cpp"
    )
    file(
      GENERATE
      OUTPUT "${SCRYDANTIC_HEADER_CHECK_SOURCE}"
      CONTENT "#include <${SCRYDANTIC_HEADER_INCLUDE}>\n"
    )
    target_sources("${TARGET}" PRIVATE "${SCRYDANTIC_HEADER_CHECK_SOURCE}")
  endforeach()
endfunction()

scrydantic_add_header_checks(
  scrydantic_json_header_checks scrydantic::json ${SCRYDANTIC_JSON_PUBLIC_HEADERS}
)
# The JSON core's headers stay C++23 without reflection, as its sources are.
set_target_properties(
  scrydantic_json_header_checks
  PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF
)
target_compile_options(scrydantic_json_header_checks PRIVATE -Werror=c++26-extensions)
scrydantic_add_header_checks(
  scrydantic_header_checks scrydantic::scrydantic ${SCRYDANTIC_PUBLIC_HEADERS}
)

# The JSON core's own tests, compiled as C++23 like the core itself. They reach
# the document type behind JsonView through the private src/ headers. The
# version test is here too, because version.hpp is one of the core's headers.
add_executable(
  scrydantic_json_tests
  json/json_compact_tests.cpp
  json/json_entry_point_tests.cpp
  json/json_document_tests.cpp
  json/json_error_tests.cpp
  json/json_fixture_tests.cpp
  json/json_rejection_tests.cpp
  json/json_view_tests.cpp
  version/version_tests.cpp
)
target_compile_features(scrydantic_json_tests PRIVATE cxx_std_23)
target_include_directories(scrydantic_json_tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
# The JSON golden fixtures are frozen, generated text, checked in as one archive
# (json/json_fixture_tests.cpp describes them) and unpacked at configure time. The corpora supply
# the prefixes the truncation replay walks.
set(
  SCRYDANTIC_JSON_FIXTURE_ARCHIVE
  "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/json/goldens.tar.xz"
)
set(SCRYDANTIC_JSON_FIXTURE_DIR "${PROJECT_BINARY_DIR}/tests/fixtures/json")
file(
  ARCHIVE_EXTRACT
  INPUT "${SCRYDANTIC_JSON_FIXTURE_ARCHIVE}"
  DESTINATION "${SCRYDANTIC_JSON_FIXTURE_DIR}"
)
set_property(
  DIRECTORY
  APPEND
  PROPERTY CMAKE_CONFIGURE_DEPENDS "${SCRYDANTIC_JSON_FIXTURE_ARCHIVE}"
)
target_compile_definitions(
  scrydantic_json_tests
  PRIVATE
    "SCRYDANTIC_JSON_FIXTURE_DIR=\"${SCRYDANTIC_JSON_FIXTURE_DIR}\""
    "SCRYDANTIC_FUZZ_CORPUS_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/fuzz/corpus\""
    "SCRYDANTIC_EXPECTED_VERSION=\"${PROJECT_VERSION}\""
)
target_link_libraries(
  scrydantic_json_tests
  PRIVATE Catch2::Catch2WithMain scrydantic::json scrydantic_project_options
)
catch_discover_tests(
  scrydantic_json_tests
  TEST_PREFIX "scrydantic.json."
  PROPERTIES LABELS json
)

# The JSON fuzz target is a libFuzzer-style LLVMFuzzerTestOneInput entry point
# over the checked-in seed corpus under fuzz/corpus/json. fuzz/replay_main.cpp
# runs every seed through it once, so the corpus is an ordinary regression test
# that a sanitizer build also runs under ASan and UBSan.
add_executable(
  scrydantic_json_fuzz_replay
  fuzz/replay_main.cpp
  fuzz/json_fuzz.cpp
)
target_compile_features(scrydantic_json_fuzz_replay PRIVATE cxx_std_23)
target_include_directories(
  scrydantic_json_fuzz_replay
  PRIVATE "${PROJECT_SOURCE_DIR}/src"
)
target_link_libraries(
  scrydantic_json_fuzz_replay
  PRIVATE scrydantic::json scrydantic_project_options
)
add_test(
  NAME scrydantic.json-fuzz-replay
  COMMAND scrydantic_json_fuzz_replay "${CMAKE_CURRENT_SOURCE_DIR}/fuzz/corpus/json"
)
set_tests_properties(
  scrydantic.json-fuzz-replay
  PROPERTIES TIMEOUT 45 LABELS "json;fuzz"
)

# The reflected codec, schemas, and tool binding, linked against Scrydantic and
# Catch2 alone, and the system's threads, on which one tool set test calls a set
# from several threads at once.
find_package(Threads REQUIRED)
add_executable(
  scrydantic_tests
  codec/adapter_tests.cpp
  codec/alias_tests.cpp
  codec/codec_boundary_tests.cpp
  codec/codec_tests.cpp
  codec/coercion_tests.cpp
  codec/compact_schema_tests.cpp
  codec/constraint_tests.cpp
  codec/container_tests.cpp
  codec/default_diagnostic_tests.cpp
  codec/default_on_error_tests.cpp
  codec/encode_into_tests.cpp
  codec/enumerator_name_tests.cpp
  codec/enumerator_title_tests.cpp
  codec/extra_tests.cpp
  codec/field_metadata_tests.cpp
  codec/flatten_tests.cpp
  codec/json_schema_tests.cpp
  codec/kind_variant_tests.cpp
  codec/literal_tests.cpp
  codec/map_tests.cpp
  codec/member_validator_tests.cpp
  codec/model_contract_tests.cpp
  codec/normalization_tests.cpp
  codec/number_spelling_tests.cpp
  codec/patch_tests.cpp
  codec/reflection_lookup_tests.cpp
  codec/rename_all_tests.cpp
  codec/schema_annotation_tests.cpp
  codec/schema_default_tests.cpp
  codec/schema_keyword_tests.cpp
  codec/skip_tests.cpp
  codec/tag_key_tests.cpp
  codec/transparent_tests.cpp
  codec/validate_tests.cpp
  codec/validator_tests.cpp
  tools/default_argument_tests.cpp
  tools/function_binding_tests.cpp
  tools/json_tool_tests.cpp
  tools/output_schema_tests.cpp
  tools/parameter_annotation_tests.cpp
  tools/result_validation_tests.cpp
  tools/supplied_parameter_tests.cpp
  tools/throwing_tool_tests.cpp
  tools/tool_binding_tests.cpp
  tools/tool_invoke_ergonomics_tests.cpp
  tools/tool_set_tests.cpp
  tools/view_call_tests.cpp
)
target_link_libraries(
  scrydantic_tests
  PRIVATE
    Catch2::Catch2WithMain
    scrydantic::scrydantic
    scrydantic_project_options
    Threads::Threads
)
target_include_directories(scrydantic_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
catch_discover_tests(
  scrydantic_tests
  TEST_PREFIX "scrydantic."
  PROPERTIES LABELS reflection
)

# Benchmarks of the JSON core, the codec, and bound tool calls. They build with
# the tests when enabled but are not registered with CTest: their numbers mean
# something only from an optimized build (benchmarks/benchmarks.cpp says how).
if(SCRYDANTIC_BUILD_BENCHMARKS)
  # Link the same cases twice so counting allocations never affects timings.
  add_library(scrydantic_benchmark_cases OBJECT benchmarks/benchmarks.cpp)
  target_link_libraries(
    scrydantic_benchmark_cases
    PUBLIC Catch2::Catch2WithMain scrydantic::scrydantic scrydantic_project_options
  )
  add_executable(scrydantic_benchmarks)
  target_link_libraries(scrydantic_benchmarks PRIVATE scrydantic_benchmark_cases)
  add_executable(scrydantic_allocations EXCLUDE_FROM_ALL benchmarks/allocations.cpp)
  target_link_libraries(scrydantic_allocations PRIVATE scrydantic_benchmark_cases)
endif()

# A binding must generate code from the declarations its own translation unit
# sees (a namespace's tools, a function's parameter names, annotations, and
# default arguments), however the linker orders the units, so the same program
# is linked in both orders.
foreach(SCRYDANTIC_LINK_ORDER IN ITEMS a_then_b b_then_a)
  if(SCRYDANTIC_LINK_ORDER STREQUAL "a_then_b")
    set(SCRYDANTIC_MULTI_TU_UNITS tools_a.cpp tools_b.cpp)
  else()
    set(SCRYDANTIC_MULTI_TU_UNITS tools_b.cpp tools_a.cpp)
  endif()
  list(TRANSFORM SCRYDANTIC_MULTI_TU_UNITS PREPEND "multi_tu/")
  add_executable(
    scrydantic_multi_tu_${SCRYDANTIC_LINK_ORDER}
    multi_tu/main.cpp
    ${SCRYDANTIC_MULTI_TU_UNITS}
  )
  target_link_libraries(
    scrydantic_multi_tu_${SCRYDANTIC_LINK_ORDER}
    PRIVATE scrydantic::scrydantic scrydantic_project_options
  )
  add_test(
    NAME "scrydantic.multi-tu-${SCRYDANTIC_LINK_ORDER}"
    COMMAND scrydantic_multi_tu_${SCRYDANTIC_LINK_ORDER}
  )
  set_tests_properties(
    "scrydantic.multi-tu-${SCRYDANTIC_LINK_ORDER}"
    PROPERTIES LABELS "reflection;multi-tu"
  )
endforeach()

# Each rejection names the type, member, function, or namespace at fault and the
# reason, with only Scrydantic's headers on the include path.
if(
  SCRYDANTIC_BUILD_COMPILE_FAIL_TESTS
  AND SCRYDANTIC_SANITIZER STREQUAL "none"
  AND NOT SCRYDANTIC_COVERAGE
)
  file(
    GLOB SCRYDANTIC_COMPILE_FAIL_SOURCES
    CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/compile_fail/*.cpp"
  )
  list(SORT SCRYDANTIC_COMPILE_FAIL_SOURCES)
  foreach(SCRYDANTIC_SOURCE IN LISTS SCRYDANTIC_COMPILE_FAIL_SOURCES)
    get_filename_component(SCRYDANTIC_STEM "${SCRYDANTIC_SOURCE}" NAME_WE)
    string(REPLACE "_" "-" SCRYDANTIC_TEST_NAME "${SCRYDANTIC_STEM}")
    add_test(
      NAME "scrydantic.compile-fail.${SCRYDANTIC_TEST_NAME}"
      COMMAND
        "${CMAKE_COMMAND}"
        "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
        "-DSOURCE_FILE=${SCRYDANTIC_SOURCE}"
        "-DPROJECT_INCLUDE_DIR=${PROJECT_SOURCE_DIR}/include"
        -P "${PROJECT_SOURCE_DIR}/cmake/ExpectCompileFailure.cmake"
    )
    set_tests_properties(
      "scrydantic.compile-fail.${SCRYDANTIC_TEST_NAME}"
      PROPERTIES LABELS compile-fail
    )
  endforeach()
endif()
