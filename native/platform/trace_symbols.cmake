# Keep local C++ function names available even in PIE and stripped installations.
execute_process(COMMAND "${NM}" --numeric-sort --defined-only --demangle "${BINARY}"
    OUTPUT_FILE "${BINARY}.symbols" RESULT_VARIABLE result)
file(SIZE "${BINARY}.symbols" symbol_size)
if(NOT result EQUAL 0 OR symbol_size EQUAL 0)
    file(REMOVE "${BINARY}.symbols")
    message(FATAL_ERROR "Cannot generate trace symbols for ${BINARY}")
endif()
