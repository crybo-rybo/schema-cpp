# Build each example like a package consumer. Examples signal failure through
# their exit codes so the documented commands double as regression tests.
function(schemacpp_example NAME)
  set(TARGET_NAME "schemacpp_${NAME}_example")
  add_executable("${TARGET_NAME}" "${NAME}.cpp")
  target_link_libraries(
    "${TARGET_NAME}"
    PRIVATE schemacpp::schemacpp schemacpp_project_options
  )
  if(SCHEMACPP_BUILD_TESTS)
    string(REPLACE "_" "-" TEST_NAME "${NAME}")
    add_test(NAME "schemacpp.example.${TEST_NAME}" COMMAND "${TARGET_NAME}")
    set_tests_properties("schemacpp.example.${TEST_NAME}" PROPERTIES LABELS example)
  endif()
endfunction()

schemacpp_example(configuration)
schemacpp_example(tool_host)
