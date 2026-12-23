cmake_minimum_required(VERSION 3.21)

include("${CMAKE_CURRENT_LIST_DIR}/run_common.cmake")
fx01_self_check()
fx01_run_configure("${SOURCE_DIR}" "${BUILD_DIR}")

# All user TUs must compile successfully first.
fx01_build("${BUILD_DIR}" user_objs user_result "user_objs.log")
if(NOT user_result EQUAL 0)
  message(FATAL_ERROR "user TUs failed to compile:\n${user_result_OUT}")
endif()

# Linking without the single implementation TU must fail at the link stage.
fx01_build("${BUILD_DIR}" missing_src link_result "missing_src.log")
if(link_result EQUAL 0)
  message(FATAL_ERROR "expected link to fail without the implementation TU")
endif()

# Only the diagnosed symbol itself may match, never a referrer, path or
# summary line.
fx01_match_link("missing" "${link_result_OUT}" matched_symbol matched_line)
message(STATUS "FX01 X04 missing_src: verdict=${matched_symbol} symbol='${matched_symbol}'")
if(matched_symbol STREQUAL "")
  message(FATAL_ERROR "no unresolved Asio/mmsg symbol in linker diagnostics:\n${link_result_OUT}")
endif()
message(STATUS "FX01 X04 missing_src matched line: ${matched_line}")

# Positive control: build with_src (the same user objects plus the single
# implementation TU), then run the subproject CTest entry in the same config.
fx01_build("${BUILD_DIR}" with_src with_result "with_src.log")
if(NOT with_result EQUAL 0)
  message(FATAL_ERROR "positive control with_src failed to build:\n${with_result_OUT}")
endif()
execute_process(
  COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${BUILD_DIR}" -C "${CONFIG}"
    -R "^with_src$" -V --no-tests=error --output-on-failure
  RESULT_VARIABLE ctest_result OUTPUT_VARIABLE ctest_out ERROR_VARIABLE ctest_err)
fx01_write_stage_log("${BUILD_DIR}/with_src_ctest.log"
  "ctest --test-dir ${BUILD_DIR} -C ${CONFIG} -R ^with_src$ -V"
  "${ctest_result}" "${ctest_out}\n${ctest_err}")
if(NOT ctest_result EQUAL 0)
  message(FATAL_ERROR "positive control with_src failed:\n${ctest_out}\n${ctest_err}")
endif()
if(NOT "${ctest_out}" MATCHES "consumer ok")
  message(FATAL_ERROR "positive control with_src did not print 'consumer ok':\n${ctest_out}")
endif()
message(STATUS "FX01 X04 missing_src: missing TU rejected with symbol '${matched_symbol}'; with_src passed (consumer ok)")
