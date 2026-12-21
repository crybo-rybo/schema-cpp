# A consumer of schemacpp, built by CI's package job (and by hand). It is not
# part of the main build. It uses schemacpp in one of two ways:
#
#   - the installed package: configure with CMAKE_PREFIX_PATH set to the
#     installation prefix;
#   - the source tree, as FetchContent or add_subdirectory() uses it: configure
#     with SCHEMACPP_SOURCE_DIR set to the repository root.
cmake_minimum_required(VERSION 3.30)
project(schemacpp_package_consumer LANGUAGES CXX)

if(DEFINED SCHEMACPP_SOURCE_DIR)
  add_subdirectory("${SCHEMACPP_SOURCE_DIR}" schemacpp)
  get_directory_property(
    SCHEMACPP_CONSUMED_VERSION
    DIRECTORY "${SCHEMACPP_SOURCE_DIR}"
    DEFINITION PROJECT_VERSION
  )
else()
  find_package(schemacpp 0.11 CONFIG REQUIRED)
  set(SCHEMACPP_CONSUMED_VERSION "${schemacpp_VERSION}")
endif()

add_executable(schemacpp_package_consumer main.cpp)
target_link_libraries(schemacpp_package_consumer PRIVATE schemacpp::schemacpp)
# The version macros must spell the version that CMake reports for the package.
target_compile_definitions(
  schemacpp_package_consumer
  PRIVATE "SCHEMACPP_EXPECTED_VERSION=\"${SCHEMACPP_CONSUMED_VERSION}\""
)

# A raw JSON client links only the compiled C++23 target, even when both
# targets are consumed in the same project.
add_executable(schemacpp_json_consumer json.cpp)
target_link_libraries(schemacpp_json_consumer PRIVATE schemacpp::json)
set_target_properties(
  schemacpp_json_consumer
  PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF
)

# A tool host can use bound handlers without enabling reflection.
add_executable(schemacpp_host_consumer host.cpp)
target_link_libraries(schemacpp_host_consumer PRIVATE schemacpp::json)
set_target_properties(
  schemacpp_host_consumer
  PROPERTIES CXX_STANDARD 26 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF
)
