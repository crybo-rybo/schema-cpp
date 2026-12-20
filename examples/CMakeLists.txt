# Build each example like a package consumer. Examples signal failure through
# their exit codes so the documented commands double as regression tests.
function(scrydantic_example NAME)
  set(TARGET_NAME "scrydantic_${NAME}_example")
  add_executable("${TARGET_NAME}" "${NAME}.cpp")
  target_link_libraries(
    "${TARGET_NAME}"
    PRIVATE scrydantic::scrydantic scrydantic_project_options
  )
  if(SCRYDANTIC_BUILD_TESTS)
    string(REPLACE "_" "-" TEST_NAME "${NAME}")
    add_test(NAME "scrydantic.example.${TEST_NAME}" COMMAND "${TARGET_NAME}")
    set_tests_properties("scrydantic.example.${TEST_NAME}" PROPERTIES LABELS example)
  endif()
endfunction()

scrydantic_example(catalog_id)
scrydantic_example(configuration)
scrydantic_example(partial_update)
scrydantic_example(tool_envelope)
scrydantic_example(tool_host)
