# CM05: entry point for the `mmsg_check_consumers` build target.
#
# The target passes the parent configuration, generator, compiler and
# MMSG_RESOLVED_ASIO_INCLUDE_DIR. This script:
#   1. validates CONFIG and requires the parent's resolved Asio include
#      directory to be the repository-pinned third_party/asio/include (real
#      normalized paths);
#   2. creates a fresh, unique BASE_DIR under ${MATRIX_ROOT}/${CONFIG} on every
#      run (never reused, never cleaned up);
#   3. includes tests/consumer/verify_matrix.cmake, so
#      the four-group matrix checks and failure exits stay in one place.

if(NOT DEFINED CONFIG OR "${CONFIG}" STREQUAL "")
  message(FATAL_ERROR "CONFIG must be set (pass -DCONFIG=<Debug|Release> before -P)")
endif()
if(NOT DEFINED MATRIX_ROOT OR "${MATRIX_ROOT}" STREQUAL "")
  message(FATAL_ERROR "MATRIX_ROOT must be set (pass -DMATRIX_ROOT=<dir> before -P)")
endif()
if(NOT DEFINED GENERATOR OR "${GENERATOR}" STREQUAL "")
  message(FATAL_ERROR "GENERATOR must be set (pass -DGENERATOR=<generator> before -P)")
endif()
if(NOT DEFINED GENERATOR_PLATFORM)
  set(GENERATOR_PLATFORM "")
endif()
set(PARENT_ASIO_INCLUDE_DIR "")
if(DEFINED MMSG_RESOLVED_ASIO_INCLUDE_DIR AND NOT "${MMSG_RESOLVED_ASIO_INCLUDE_DIR}" STREQUAL "")
  set(PARENT_ASIO_INCLUDE_DIR "${MMSG_RESOLVED_ASIO_INCLUDE_DIR}")
elseif(DEFINED MMSG_ASIO_INCLUDE_DIR AND NOT "${MMSG_ASIO_INCLUDE_DIR}" STREQUAL "")
  set(PARENT_ASIO_INCLUDE_DIR "${MMSG_ASIO_INCLUDE_DIR}")
endif()
if("${PARENT_ASIO_INCLUDE_DIR}" STREQUAL "")
  message(FATAL_ERROR "MMSG_RESOLVED_ASIO_INCLUDE_DIR must be set by the parent build")
endif()

get_filename_component(CONSUMER_DIR "${CMAKE_CURRENT_LIST_DIR}/../consumer" ABSOLUTE)
get_filename_component(ROOT_DIR "${CONSUMER_DIR}/../.." ABSOLUTE)
set(PINNED_ASIO_INCLUDE_DIR "${ROOT_DIR}/third_party/asio/include")
if(NOT EXISTS "${PINNED_ASIO_INCLUDE_DIR}/asio/version.hpp")
  message(FATAL_ERROR "Pinned Asio not found at ${PINNED_ASIO_INCLUDE_DIR}")
endif()
file(REAL_PATH "${PINNED_ASIO_INCLUDE_DIR}" pinned_asio_real)
file(REAL_PATH "${PARENT_ASIO_INCLUDE_DIR}" parent_asio_real)
if(NOT parent_asio_real STREQUAL pinned_asio_real)
  message(FATAL_ERROR
    "mmsg_check_consumers verifies the repository-pinned Asio only: "
    "parent resolved Asio include '${PARENT_ASIO_INCLUDE_DIR}' (-> ${parent_asio_real}) "
    "differs from pinned '${PINNED_ASIO_INCLUDE_DIR}' (-> ${pinned_asio_real}). "
    "The matrix hard-codes the pinned Asio include; regular builds, CTest and "
    "explicit-Asio consumer builds are unaffected.")
endif()
message(STATUS "CM05 matrix asio_include=${parent_asio_real} (pinned) config=${CONFIG} generator=${GENERATOR} platform=${GENERATOR_PLATFORM}")
if(DEFINED MMSG_INSTALL AND NOT MMSG_INSTALL)
  message(STATUS "MMSG_INSTALL=OFF: running the source consumer matrix only")
endif()

# Unique run directory per invocation (generated at run time, never cached).
string(RANDOM LENGTH 8 ALPHABET 0123456789abcdef suffix)
get_filename_component(MATRIX_ROOT_ABS "${MATRIX_ROOT}" ABSOLUTE)
set(BASE_DIR "${MATRIX_ROOT_ABS}/${CONFIG}/${suffix}")
if(EXISTS "${BASE_DIR}")
  message(FATAL_ERROR "Generated BASE_DIR already exists: ${BASE_DIR}; refusing to reuse it")
endif()
file(MAKE_DIRECTORY "${BASE_DIR}")
message(STATUS "CM05 matrix base_dir=${BASE_DIR}")

include("${CMAKE_CURRENT_LIST_DIR}/../consumer/verify_matrix.cmake")
