cmake_minimum_required(VERSION 3.21)

foreach(required PARENT_BUILD_DIR MATRIX_ROOT CONFIG GENERATOR CXX_COMPILER
                 PACKAGE_VERSION INSTALL_INCLUDE_DIR INSTALL_PACKAGE_DIR ASIO_INCLUDE_DIR)
  if("${${required}}" STREQUAL "")
    message(FATAL_ERROR "${required} is required by check_installed.cmake")
  endif()
endforeach()
file(READ "${ASIO_INCLUDE_DIR}/asio/version.hpp" asio_version_header)
if(NOT asio_version_header MATCHES "#define ASIO_VERSION 103802[ \t\r\n]")
  message(FATAL_ERROR "mmsg_check_installed requires standalone Asio 1.38.2")
endif()

string(RANDOM LENGTH 8 ALPHABET 0123456789abcdef suffix)
set(base "${MATRIX_ROOT}/${CONFIG}/${suffix}")
if(EXISTS "${base}")
  message(FATAL_ERROR "Install check directory already exists: ${base}")
endif()
file(MAKE_DIRECTORY "${base}")
message(STATUS "Installed consumer check: ${base}")

set(initial_prefix "${base}/initial")
set(moved_prefix "${base}/relocated prefix")
execute_process(COMMAND "${CMAKE_COMMAND}" --install "${PARENT_BUILD_DIR}"
    --config "${CONFIG}" --prefix "${initial_prefix}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc STREQUAL "0")
  message(FATAL_ERROR "Install failed (${rc}):\n${out}\n${err}")
endif()
file(RENAME "${initial_prefix}" "${moved_prefix}")
if(EXISTS "${initial_prefix}" OR NOT EXISTS "${moved_prefix}/${INSTALL_PACKAGE_DIR}/mmsg_on_asioConfig.cmake")
  message(FATAL_ERROR "The package was not moved to ${moved_prefix}")
endif()

set(asio_headers "${base}/asio/include")
file(COPY "${ASIO_INCLUDE_DIR}/" DESTINATION "${asio_headers}")
set(asio_package "${base}/asio/package")
file(MAKE_DIRECTORY "${asio_package}")
configure_file("${CMAKE_CURRENT_LIST_DIR}/../installed/asioConfig.cmake.in"
  "${asio_package}/asioConfig.cmake" @ONLY)

set(client "${base}/client")
file(COPY "${CMAKE_CURRENT_LIST_DIR}/../installed/" DESTINATION "${client}"
  FILES_MATCHING PATTERN "CMakeLists.txt" PATTERN "*.cpp")

# Relative Asio directory placed inside the parent client source tree only, so
# resolving relative to mmsg-source or cwd would fail.
set(client_relative_asio "${client}/vendor/asio/include")
file(COPY "${ASIO_INCLUDE_DIR}/" DESTINATION "${client_relative_asio}")

get_filename_component(source_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(source_subset "${base}/mmsg-source")
file(COPY
  "${source_root}/CMakeLists.txt"
  "${source_root}/LICENSE"
  "${source_root}/NOTICE"
  "${source_root}/cmake"
  "${source_root}/include"
  DESTINATION "${source_subset}")

set(generator_args -G "${GENERATOR}")
if(GENERATOR_PLATFORM)
  list(APPEND generator_args -A "${GENERATOR_PLATFORM}")
endif()
if(GENERATOR_TOOLSET)
  list(APPEND generator_args -T "${GENERATOR_TOOLSET}")
endif()
if(GENERATOR_INSTANCE)
  list(APPEND generator_args "-DCMAKE_GENERATOR_INSTANCE=${GENERATOR_INSTANCE}")
endif()
if(NOT GENERATOR MATCHES "Visual Studio|Xcode")
  list(APPEND generator_args "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}")
endif()
if(NOT IS_MULTI_CONFIG)
  list(APPEND generator_args "-DCMAKE_BUILD_TYPE=${CONFIG}")
endif()

function(check_client name expected_error version)
  set(dir "${base}/${name}")
  execute_process(COMMAND "${CMAKE_COMMAND}" -S "${client}" -B "${dir}"
      ${generator_args} -DBUILD_TESTING=ON "-DEXPECTED_VERSION=${version}"
      -DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF -DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=OFF
      "-DTEST_CXX_COMPILER=${CXX_COMPILER}" ${ARGN}
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(expected_error)
    string(REGEX REPLACE "[ \r\n\t]+" " " diagnostic "${out}\n${err}")
    if(rc STREQUAL "0" OR NOT diagnostic MATCHES "${expected_error}")
      message(FATAL_ERROR "${name}: expected configure failure matching '${expected_error}', got ${rc}:\n${out}\n${err}")
    endif()
    message(STATUS "${name}: configure rejected as expected (${expected_error})")
    return()
  endif()
  if(NOT rc STREQUAL "0")
    message(FATAL_ERROR "${name}: configure failed (${rc}):\n${out}\n${err}")
  endif()

  execute_process(COMMAND "${CMAKE_COMMAND}" --build "${dir}" --config "${CONFIG}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT rc STREQUAL "0")
    message(FATAL_ERROR "${name}: build failed (${rc}):\n${out}\n${err}")
  endif()
  execute_process(COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${dir}" -C "${CONFIG}"
      --no-tests=error --output-on-failure --output-log "${dir}/ctest.log"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT rc STREQUAL "0")
    message(FATAL_ERROR "${name}: CTest failed (${rc}):\n${out}\n${err}")
  endif()
  message(STATUS "${name} (${CONFIG}):\n${out}")
endfunction()

set(package_args "-DTEST_PACKAGE_PREFIX=${moved_prefix}"
  "-DTEST_PACKAGE_DIR=${moved_prefix}/${INSTALL_PACKAGE_DIR}"
  "-DTEST_PACKAGE_INCLUDE=${moved_prefix}/${INSTALL_INCLUDE_DIR}")
string(REGEX MATCH "^[0-9]+[.][0-9]+" requested_version "${PACKAGE_VERSION}")

# 1-3. Explicit absolute and relative MMSG_ASIO_INCLUDE_DIR (installed and source).
check_client(include "" "${requested_version}" ${package_args}
  "-DMMSG_ASIO_INCLUDE_DIR=${asio_headers}" -DCMAKE_DISABLE_FIND_PACKAGE_asio=ON)
check_client(installed-relative-include "" "${PACKAGE_VERSION}" ${package_args}
  -DMMSG_ASIO_INCLUDE_DIR=vendor/asio/include
  "-DTEST_EXPECTED_ASIO_INCLUDE=${client_relative_asio}"
  -DCMAKE_DISABLE_FIND_PACKAGE_asio=ON)
check_client(source-relative-include "" "${PACKAGE_VERSION}"
  "-DSOURCE_UNDER_TEST=${source_subset}"
  -DMMSG_ASIO_INCLUDE_DIR=vendor/asio/include
  "-DTEST_EXPECTED_ASIO_INCLUDE=${client_relative_asio}"
  -DCMAKE_DISABLE_FIND_PACKAGE_asio=ON)

# 4-6. Standard asio::asio target and external asioConfig.cmake.
check_client(target "" "${PACKAGE_VERSION}" ${package_args}
  -DPROVIDER_TARGET=ON "-DTEST_ASIO_INCLUDE=${asio_headers}" -DCMAKE_DISABLE_FIND_PACKAGE_asio=ON)
check_client(asio-package "" "${PACKAGE_VERSION}" ${package_args}
  "-Dasio_DIR=${asio_package}" "-DTEST_ASIO_PACKAGE_DIR=${asio_package}")
check_client(source "" "${PACKAGE_VERSION}"
  "-DSOURCE_UNDER_TEST=${source_subset}" -DPROVIDER_TARGET=ON "-DTEST_ASIO_INCLUDE=${asio_headers}"
  -DCMAKE_DISABLE_FIND_PACKAGE_asio=ON)

# 7. Host-owned private Asio target (mmsg_on_asio passes through without blocking).
check_client(installed-host-owned "" "${PACKAGE_VERSION}" ${package_args}
  -DHOST_OWNED_ASIO=ON "-DTEST_ASIO_INCLUDE=${asio_headers}"
  -DCMAKE_DISABLE_FIND_PACKAGE_asio=ON)
check_client(source-host-owned "" "${PACKAGE_VERSION}"
  "-DSOURCE_UNDER_TEST=${source_subset}" -DHOST_OWNED_ASIO=ON
  "-DTEST_ASIO_INCLUDE=${asio_headers}" -DCMAKE_DISABLE_FIND_PACKAGE_asio=ON)

# 8. Pure packaging install from a source tree without third_party and without Asio.
set(no_asio_build "${base}/install-no-asio-build")
set(no_asio_prefix "${base}/install-no-asio-prefix")
execute_process(COMMAND "${CMAKE_COMMAND}" -S "${source_subset}" -B "${no_asio_build}"
    ${generator_args} -DBUILD_TESTING=OFF -DMMSG_INSTALL=ON
    -DCMAKE_DISABLE_FIND_PACKAGE_asio=ON
    -DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF -DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=OFF
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc STREQUAL "0")
  message(FATAL_ERROR "install-no-asio: configure failed (${rc}):\n${out}\n${err}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" --install "${no_asio_build}"
    --config "${CONFIG}" --prefix "${no_asio_prefix}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc STREQUAL "0")
  message(FATAL_ERROR "install-no-asio: install failed (${rc}):\n${out}\n${err}")
endif()
set(no_asio_targets_file "${no_asio_prefix}/${INSTALL_PACKAGE_DIR}/mmsg_on_asioTargets.cmake")
if(NOT EXISTS "${no_asio_prefix}/${INSTALL_PACKAGE_DIR}/mmsg_on_asioConfig.cmake" OR
    NOT EXISTS "${no_asio_targets_file}")
  message(FATAL_ERROR "install-no-asio: installed CMake package files missing under ${no_asio_prefix}")
endif()
file(READ "${no_asio_targets_file}" no_asio_targets_txt)
if(no_asio_targets_txt MATCHES "third_party|asio::asio|host_asio")
  message(FATAL_ERROR "install-no-asio: unexpected Asio reference in exported targets:\n${no_asio_targets_txt}")
endif()
message(STATUS "install-no-asio (${CONFIG}): packaged cleanly without Asio")

# 9. Negative configuration diagnostics.
string(REGEX MATCH "^[0-9]+" major "${PACKAGE_VERSION}")
math(EXPR next_major "${major} + 1")
check_client(wrong-version "compatible with requested version" "${next_major}.0" ${package_args}
  "-DMMSG_ASIO_INCLUDE_DIR=${asio_headers}")
check_client(wrong-include "must contain asio.hpp and asio/version.hpp" "${PACKAGE_VERSION}" ${package_args}
  "-DMMSG_ASIO_INCLUDE_DIR=${base}/invalid-asio")
check_client(source-wrong-include "must contain asio.hpp and asio/version.hpp" "${PACKAGE_VERSION}"
  "-DSOURCE_UNDER_TEST=${source_subset}" "-DMMSG_ASIO_INCLUDE_DIR=${base}/invalid-asio")
