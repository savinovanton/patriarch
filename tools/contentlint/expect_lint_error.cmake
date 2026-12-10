execute_process(
    COMMAND "${CONTENTLINT}" --root "${CORPUS}" --no-rules --strict
    RESULT_VARIABLE status
    OUTPUT_VARIABLE output
    ERROR_VARIABLE errors
)
if(NOT status STREQUAL "1")
    message(FATAL_ERROR "Expected lint error (exit 1), got ${status} for ${CORPUS}\n${output}${errors}")
endif()
