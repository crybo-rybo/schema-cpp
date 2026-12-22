# A project of its own, as a consumer of the library would have it. The library's own
# build does not include it.
cmake_minimum_required(VERSION 3.30)
project(mcp-notes LANGUAGES CXX)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

# schema-cpp is an installed package (CMAKE_PREFIX_PATH), or its source tree
# (SCHEMACPP_SOURCE_DIR).
if(DEFINED SCHEMACPP_SOURCE_DIR)
  add_subdirectory("${SCHEMACPP_SOURCE_DIR}" schema-cpp)
else()
  find_package(schema-cpp 0.12 CONFIG REQUIRED)
endif()

add_executable(mcp-notes main.cpp server.cpp)
target_link_libraries(mcp-notes PRIVATE schema-cpp::schema-cpp)
target_compile_options(mcp-notes PRIVATE -Wall -Wextra)

include(CTest)
if(BUILD_TESTING)
  find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
  add_executable(mcp-odd-tools tests/odd_tools.cpp server.cpp)
  target_include_directories(mcp-odd-tools PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(mcp-odd-tools PRIVATE schema-cpp::schema-cpp)
  add_test(
    NAME mcp-server
    COMMAND
      Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/server_test.py"
      $<TARGET_FILE:mcp-notes> $<TARGET_FILE:mcp-odd-tools>
  )
  set_tests_properties(mcp-server PROPERTIES TIMEOUT 60)
endif()
