cmake_minimum_required(VERSION 3.30)
project(docs-server VERSION 0.1.0 LANGUAGES CXX)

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
  find_package(schema-cpp 0.11 CONFIG REQUIRED)
endif()

add_executable(docs-server src/main.cpp src/documents.cpp src/server.cpp src/tools.cpp)
target_link_libraries(docs-server PRIVATE schema-cpp::schema-cpp)
target_compile_options(docs-server PRIVATE -Wall -Wextra)
target_compile_definitions(docs-server PRIVATE "DOCS_SERVER_VERSION=\"${PROJECT_VERSION}\"")

include(CTest)
if(BUILD_TESTING)
  find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
  add_executable(docs-server-odd-tools tests/odd_tools.cpp src/server.cpp)
  target_include_directories(docs-server-odd-tools PRIVATE src)
  target_link_libraries(docs-server-odd-tools PRIVATE schema-cpp::schema-cpp)
  add_test(
    NAME docs-server
    COMMAND
      Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/server_test.py"
      $<TARGET_FILE:docs-server> $<TARGET_FILE:docs-server-odd-tools>
  )
  set_tests_properties(docs-server PROPERTIES TIMEOUT 60)
endif()
