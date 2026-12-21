# schemacpp_project_options: the warning, hardening, sanitizer, and coverage
# flags of schema-cpp's own targets (the JSON core, tests, examples, and
# benchmarks). It is never installed or exported, so no consumer sees them.

add_library(schemacpp_project_options INTERFACE)

# High-signal warnings that GCC reports without false positives on this code,
# reflection and splices included. -Wuseless-cast and -Wduplicated-branches are
# left out on purpose: both misfire on generic code, where a cast or a branch
# is redundant for some instantiations only.
target_compile_options(
  schemacpp_project_options
  INTERFACE
    -Wall
    -Wextra
    -Wpedantic
    -Wconversion
    -Wsign-conversion
    -Wdouble-promotion
    -Wshadow
    -Wold-style-cast
    -Wcast-qual
    -Wextra-semi
    -Wnon-virtual-dtor
    -Woverloaded-virtual
    -Wnull-dereference
    -Wformat=2
    -Wimplicit-fallthrough
    -Wduplicated-cond
    -Wlogical-op
    -Wundef
)
if(SCHEMACPP_WARNINGS_AS_ERRORS)
  target_compile_options(schemacpp_project_options INTERFACE -Werror)
endif()

# Debug builds check libstdc++'s preconditions (an index in range, an engaged
# optional, a non-empty container's front), which changes no ABI.
target_compile_definitions(
  schemacpp_project_options
  INTERFACE "$<$<CONFIG:Debug>:_GLIBCXX_ASSERTIONS>"
)

if(SCHEMACPP_SANITIZER STREQUAL "address-undefined")
  set(
    SCHEMACPP_SANITIZER_FLAGS
    -fsanitize=address,undefined
    -fno-sanitize-recover=undefined
  )
elseif(SCHEMACPP_SANITIZER STREQUAL "thread")
  set(SCHEMACPP_SANITIZER_FLAGS -fsanitize=thread)
elseif(NOT SCHEMACPP_SANITIZER STREQUAL "none")
  message(FATAL_ERROR "Unsupported SCHEMACPP_SANITIZER: ${SCHEMACPP_SANITIZER}")
endif()
if(SCHEMACPP_SANITIZER_FLAGS)
  target_compile_options(
    schemacpp_project_options
    INTERFACE ${SCHEMACPP_SANITIZER_FLAGS} -fno-omit-frame-pointer
  )
  target_link_options(
    schemacpp_project_options
    INTERFACE ${SCHEMACPP_SANITIZER_FLAGS}
  )
endif()

# gcov instrumentation for scripts/coverage.sh. Header-only code is counted in
# every test that instantiates it; consteval code runs in the compiler and is
# not counted at all. The counters are updated atomically, because a test calls
# one tool set from several threads at once: plain updates there lose counts,
# and gcov then derives a negative count for a branch, which gcovr refuses.
if(SCHEMACPP_COVERAGE)
  target_compile_options(
    schemacpp_project_options
    INTERFACE --coverage -fprofile-update=atomic
  )
  target_link_options(schemacpp_project_options INTERFACE --coverage)
endif()
