include("${COMMON_SCRIPT}")

# B02: the platform gate must fail to compile when the backend is disabled.
# Runs the isolated sub-build in the parent's configuration (Debug/Release) and
# with the parent's generator, toolset, compiler and Asio include path, using
# the shared fx01_run_configure()/fx01_build() helpers.
set(FX01_TARGET "mmsg_b02_compile_fail")

if("${MMSG_FAIL_DEFINE}" STREQUAL "" OR "${FAIL_DEFINE}" STREQUAL "")
  message(FATAL_ERROR "B02 requires non-empty MMSG_FAIL_DEFINE and FAIL_DEFINE (config=${CONFIG}, target=${FX01_TARGET}, got '${MMSG_FAIL_DEFINE}' / '${FAIL_DEFINE}')")
endif()
if(NOT "${MMSG_FAIL_DEFINE}" STREQUAL "${FAIL_DEFINE}")
  message(FATAL_ERROR "B02 define mismatch (config=${CONFIG}, target=${FX01_TARGET}, MMSG_FAIL_DEFINE='${MMSG_FAIL_DEFINE}', FAIL_DEFINE='${FAIL_DEFINE}')")
endif()

fx01_run_configure("${SOURCE_DIR}" "${BUILD_DIR}")
fx01_build("${BUILD_DIR}" "${FX01_TARGET}" result "build.log")

if(NOT "${result}" MATCHES "^-?[0-9]+$")
  message(FATAL_ERROR "build command failed to start (config=${CONFIG}, target=${FX01_TARGET}, expected='${EXPECTED}'): ${result}\n${result_OUT}")
endif()
if(result EQUAL 0)
  message(FATAL_ERROR "expected compilation to fail with ${FAIL_DEFINE} (config=${CONFIG}, target=${FX01_TARGET}, expected='${EXPECTED}'):\n${result_OUT}")
endif()
if(NOT result_OUT MATCHES "${EXPECTED}")
  message(FATAL_ERROR "compilation failed for an unexpected reason (config=${CONFIG}, target=${FX01_TARGET}, expected='${EXPECTED}', actual_exit=${result}):\n${result_OUT}")
endif()
message(STATUS "FX01 B02: config=${CONFIG} target=${FX01_TARGET} define=${FAIL_DEFINE} matched '${EXPECTED}' (log ${BUILD_DIR}/build.log)")
