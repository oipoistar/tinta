if(NOT DEFINED TEST_BINARY OR NOT DEFINED TEST_DIR OR NOT DEFINED TEST_DOC)
    message(FATAL_ERROR "TEST_BINARY, TEST_DIR and TEST_DOC are required")
endif()
file(MAKE_DIRECTORY "${TEST_DIR}")
file(COPY "${TEST_BINARY}" DESTINATION "${TEST_DIR}")
# A settings.ini beside the program keeps the test out of the user's own
file(WRITE "${TEST_DIR}/settings.ini"
    "[Settings]\nhasAskedFileAssociation=1\ncheckUpdates=0\nfollowSystemTheme=0\nlanguage=en\n")
get_filename_component(TEST_NAME "${TEST_BINARY}" NAME)

execute_process(COMMAND "${TEST_DIR}/${TEST_NAME}" --timestamp-tests "${TEST_DOC}"
    WORKING_DIRECTORY "${TEST_DIR}" RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Timestamp tests failed: ${result}")
endif()
