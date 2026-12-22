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
foreach(SCHEMACPP_CATCH_TARGET IN ITEMS Catch2 Catch2WithMain)
  target_compile_features("${SCHEMACPP_CATCH_TARGET}" PRIVATE cxx_std_23)
endforeach()
list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")
include(Catch)

# Every public header must compile on its own, so each one becomes a lone
# translation unit that includes nothing else, on an object target of its own
# per library: the JSON core's headers as C++23, the rest as C++26.
file(MAKE_DIRECTORY "${PROJECT_BINARY_DIR}/generated/header_checks")
function(schemacpp_add_header_checks TARGET LIBRARY)
  add_library("${TARGET}" OBJECT)
  # Keep one translation unit per header even in a unity build.
  set_target_properties("${TARGET}" PROPERTIES UNITY_BUILD OFF)
  target_link_libraries("${TARGET}" PRIVATE "${LIBRARY}" schemacpp_project_options)
  foreach(SCHEMACPP_HEADER IN LISTS ARGN)
    string(REGEX REPLACE "^include/" "" SCHEMACPP_HEADER_INCLUDE "${SCHEMACPP_HEADER}")
    string(MAKE_C_IDENTIFIER "${SCHEMACPP_HEADER_INCLUDE}" SCHEMACPP_HEADER_ID)
    set(
      SCHEMACPP_HEADER_CHECK_SOURCE
      "${PROJECT_BINARY_DIR}/generated/header_checks/${SCHEMACPP_HEADER_ID}.cpp"
    )
    file(
      GENERATE
      OUTPUT "${SCHEMACPP_HEADER_CHECK_SOURCE}"
      CONTENT "#include <${SCHEMACPP_HEADER_INCLUDE}>\n"
    )
    target_sources("${TARGET}" PRIVATE "${SCHEMACPP_HEADER_CHECK_SOURCE}")
  endforeach()
endfunction()

schemacpp_add_header_checks(
  schemacpp_json_header_checks schemacpp::json ${SCHEMACPP_JSON_PUBLIC_HEADERS}
)
# The JSON core's headers stay C++23 without reflection, as its sources are.
set_target_properties(
  schemacpp_json_header_checks
  PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF
)
target_compile_options(schemacpp_json_header_checks PRIVATE -Werror=c++26-extensions)
schemacpp_add_header_checks(
  schemacpp_header_checks schemacpp::schemacpp ${SCHEMACPP_PUBLIC_HEADERS}
)

# The JSON core's own tests, compiled as C++23 like the core itself. They reach
# the document type behind JsonView through the private src/ headers. The
# version test is here too, because version.hpp is one of the core's headers.
add_executable(
  schemacpp_json_tests
  json/json_base64_tests.cpp
  json/json_compact_tests.cpp
  json/json_entry_point_tests.cpp
  json/json_document_tests.cpp
  json/json_error_tests.cpp
  json/json_fixture_tests.cpp
  json/json_rejection_tests.cpp
  json/json_view_tests.cpp
  version/version_tests.cpp
)
target_compile_features(schemacpp_json_tests PRIVATE cxx_std_23)
target_include_directories(schemacpp_json_tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
# The JSON golden fixtures are frozen, generated text, checked in as one archive
# (json/json_fixture_tests.cpp describes them) and unpacked at configure time. The corpora supply
# the prefixes the truncation replay walks.
set(
  SCHEMACPP_JSON_FIXTURE_ARCHIVE
  "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/json/goldens.tar.xz"
)
set(SCHEMACPP_JSON_FIXTURE_DIR "${PROJECT_BINARY_DIR}/tests/fixtures/json")
file(
  ARCHIVE_EXTRACT
  INPUT "${SCHEMACPP_JSON_FIXTURE_ARCHIVE}"
  DESTINATION "${SCHEMACPP_JSON_FIXTURE_DIR}"
)
set_property(
  DIRECTORY
  APPEND
  PROPERTY CMAKE_CONFIGURE_DEPENDS "${SCHEMACPP_JSON_FIXTURE_ARCHIVE}"
)
target_compile_definitions(
  schemacpp_json_tests
  PRIVATE
    "SCHEMACPP_JSON_FIXTURE_DIR=\"${SCHEMACPP_JSON_FIXTURE_DIR}\""
    "SCHEMACPP_FUZZ_CORPUS_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/fuzz/corpus\""
    "SCHEMACPP_EXPECTED_VERSION=\"${PROJECT_VERSION}\""
)
target_link_libraries(
  schemacpp_json_tests
  PRIVATE Catch2::Catch2WithMain schemacpp::json schemacpp_project_options
)
catch_discover_tests(
  schemacpp_json_tests
  TEST_PREFIX "schemacpp.json."
  PROPERTIES LABELS json
)

# The JSON fuzz target is a libFuzzer-style LLVMFuzzerTestOneInput entry point
# over the checked-in seed corpus under fuzz/corpus/json. fuzz/replay_main.cpp
# runs every seed through it once, so the corpus is an ordinary regression test
# that a sanitizer build also runs under ASan and UBSan.
# scripts/fuzz.sh fuzzes the same entry point with libFuzzer.
add_executable(
  schemacpp_json_fuzz_replay
  fuzz/replay_main.cpp
  fuzz/json_fuzz.cpp
)
target_compile_features(schemacpp_json_fuzz_replay PRIVATE cxx_std_23)
target_include_directories(
  schemacpp_json_fuzz_replay
  PRIVATE "${PROJECT_SOURCE_DIR}/src"
)
target_link_libraries(
  schemacpp_json_fuzz_replay
  PRIVATE schemacpp::json schemacpp_project_options
)
add_test(
  NAME schemacpp.json-fuzz-replay
  COMMAND schemacpp_json_fuzz_replay "${CMAKE_CURRENT_SOURCE_DIR}/fuzz/corpus/json"
)
set_tests_properties(
  schemacpp.json-fuzz-replay
  PROPERTIES TIMEOUT 45 LABELS "json;fuzz"
)

# The reflected codec, schemas, and tool binding, linked against schemacpp and
# Catch2 alone, and the system's threads, on which one tool set test calls a set
# from several threads at once.
find_package(Threads REQUIRED)
add_executable(
  schemacpp_tests
  codec/adapter_tests.cpp
  codec/bytes_tests.cpp
  codec/codec_boundary_tests.cpp
  codec/codec_tests.cpp
  codec/coercion_tests.cpp
  codec/compact_schema_tests.cpp
  codec/constraint_tests.cpp
  codec/container_tests.cpp
  codec/declaration_order_tests.cpp
  codec/default_on_error_tests.cpp
  codec/enumerator_name_tests.cpp
  codec/enumerator_title_tests.cpp
  codec/field_metadata_tests.cpp
  codec/flatten_tests.cpp
  codec/json_kind_tests.cpp
  codec/json_schema_tests.cpp
  codec/kind_variant_tests.cpp
  codec/map_tests.cpp
  codec/member_mapping_tests.cpp
  codec/member_validator_tests.cpp
  codec/normalization_tests.cpp
  codec/number_spelling_tests.cpp
  codec/patch_tests.cpp
  codec/rename_all_tests.cpp
  codec/require_all_members_tests.cpp
  codec/round_trip_tests.cpp
  codec/schema_annotation_tests.cpp
  codec/schema_default_tests.cpp
  codec/schema_keyword_tests.cpp
  codec/strict_schema_tests.cpp
  codec/tag_key_tests.cpp
  codec/transparent_tests.cpp
  codec/validate_tests.cpp
  codec/validator_tests.cpp
  tools/default_argument_tests.cpp
  tools/failure_message_tests.cpp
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
  schemacpp_tests
  PRIVATE
    Catch2::Catch2WithMain
    schemacpp::schemacpp
    schemacpp_project_options
    Threads::Threads
)
target_include_directories(schemacpp_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
catch_discover_tests(
  schemacpp_tests
  TEST_PREFIX "schemacpp."
  PROPERTIES LABELS reflection
)

# Benchmarks of the JSON core, the codec, and bound tool calls. They build with
# the tests when enabled but are not registered with CTest: their numbers mean
# something only from an optimized build (benchmarks/benchmarks.cpp says how).
if(SCHEMACPP_BUILD_BENCHMARKS)
  add_executable(schemacpp_benchmarks benchmarks/benchmarks.cpp)
  target_link_libraries(
    schemacpp_benchmarks
    PRIVATE Catch2::Catch2WithMain schemacpp::schemacpp schemacpp_project_options
  )
endif()

# A binding must generate code from the declarations its own translation unit
# sees (a namespace's tools, a function's parameter names, annotations, and
# default arguments), however the linker orders the units, so the same program
# is linked in both orders.
foreach(SCHEMACPP_LINK_ORDER IN ITEMS a_then_b b_then_a)
  if(SCHEMACPP_LINK_ORDER STREQUAL "a_then_b")
    set(SCHEMACPP_MULTI_TU_UNITS tools_a.cpp tools_b.cpp)
  else()
    set(SCHEMACPP_MULTI_TU_UNITS tools_b.cpp tools_a.cpp)
  endif()
  list(TRANSFORM SCHEMACPP_MULTI_TU_UNITS PREPEND "multi_tu/")
  add_executable(
    schemacpp_multi_tu_${SCHEMACPP_LINK_ORDER}
    multi_tu/main.cpp
    ${SCHEMACPP_MULTI_TU_UNITS}
  )
  target_link_libraries(
    schemacpp_multi_tu_${SCHEMACPP_LINK_ORDER}
    PRIVATE schemacpp::schemacpp schemacpp_project_options
  )
  add_test(
    NAME "schemacpp.multi-tu-${SCHEMACPP_LINK_ORDER}"
    COMMAND schemacpp_multi_tu_${SCHEMACPP_LINK_ORDER}
  )
  set_tests_properties(
    "schemacpp.multi-tu-${SCHEMACPP_LINK_ORDER}"
    PROPERTIES LABELS "reflection;multi-tu"
  )
endforeach()

# Each rejection names the type, member, function, or namespace at fault and the
# reason, with only schemacpp's headers on the include path.
if(
  SCHEMACPP_BUILD_COMPILE_FAIL_TESTS
  AND SCHEMACPP_SANITIZER STREQUAL "none"
  AND NOT SCHEMACPP_COVERAGE
)
  file(
    GLOB SCHEMACPP_COMPILE_FAIL_SOURCES
    CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/compile_fail/*.cpp"
  )
  list(SORT SCHEMACPP_COMPILE_FAIL_SOURCES)
  foreach(SCHEMACPP_SOURCE IN LISTS SCHEMACPP_COMPILE_FAIL_SOURCES)
    get_filename_component(SCHEMACPP_STEM "${SCHEMACPP_SOURCE}" NAME_WE)
    string(REPLACE "_" "-" SCHEMACPP_TEST_NAME "${SCHEMACPP_STEM}")
    add_test(
      NAME "schemacpp.compile-fail.${SCHEMACPP_TEST_NAME}"
      COMMAND
        "${CMAKE_COMMAND}"
        "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
        "-DSOURCE_FILE=${SCHEMACPP_SOURCE}"
        "-DPROJECT_INCLUDE_DIR=${PROJECT_SOURCE_DIR}/include"
        -P "${PROJECT_SOURCE_DIR}/cmake/ExpectCompileFailure.cmake"
    )
    set_tests_properties(
      "schemacpp.compile-fail.${SCHEMACPP_TEST_NAME}"
      PROPERTIES LABELS compile-fail
    )
  endforeach()
endif()
