add_executable(mmsg_descriptor_smoke descriptor_smoke.cpp)
target_link_libraries(mmsg_descriptor_smoke PRIVATE mmsg::mmsg)
target_compile_definitions(mmsg_descriptor_smoke PRIVATE
  MMSG_EXPECTED_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
  MMSG_EXPECTED_VERSION_MINOR=${PROJECT_VERSION_MINOR}
  MMSG_EXPECTED_VERSION_PATCH=${PROJECT_VERSION_PATCH})
add_test(NAME mmsg.descriptors.asio_loopback COMMAND mmsg_descriptor_smoke)
set_tests_properties(mmsg.descriptors.asio_loopback PROPERTIES
  LABELS "smoke" TIMEOUT 10)

add_executable(mmsg_socket_bridge socket_bridge.cpp)
target_link_libraries(mmsg_socket_bridge PRIVATE mmsg::mmsg)
add_test(NAME mmsg.B01 COMMAND mmsg_socket_bridge B01)
set_tests_properties(mmsg.B01 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.B02 COMMAND mmsg_socket_bridge B02)
set_tests_properties(mmsg.B02 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.B03 COMMAND mmsg_socket_bridge B03)
set_tests_properties(mmsg.B03 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.B04 COMMAND mmsg_socket_bridge B04)
set_tests_properties(mmsg.B04 PROPERTIES TIMEOUT 10)

add_executable(mmsg_batch_layout batch_layout.cpp)
target_link_libraries(mmsg_batch_layout PRIVATE mmsg::mmsg)
add_test(NAME mmsg.D01 COMMAND mmsg_batch_layout D01)
set_tests_properties(mmsg.D01 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.D02 COMMAND mmsg_batch_layout D02)
set_tests_properties(mmsg.D02 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.D03 COMMAND mmsg_batch_layout D03)
set_tests_properties(mmsg.D03 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.D04 COMMAND mmsg_batch_layout D04)
set_tests_properties(mmsg.D04 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.D05 COMMAND mmsg_batch_layout D05)
set_tests_properties(mmsg.D05 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.D06 COMMAND mmsg_batch_layout D06)
set_tests_properties(mmsg.D06 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.D07 COMMAND mmsg_batch_layout D07)
set_tests_properties(mmsg.D07 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.D08 COMMAND mmsg_batch_layout D08)
set_tests_properties(mmsg.D08 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.D09 COMMAND mmsg_batch_layout D09)
set_tests_properties(mmsg.D09 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.D10 COMMAND mmsg_batch_layout D10)
set_tests_properties(mmsg.D10 PROPERTIES TIMEOUT 10)

add_executable(mmsg_sync_ops sync_ops.cpp)
target_link_libraries(mmsg_sync_ops PRIVATE mmsg::mmsg)
add_test(NAME mmsg.S01 COMMAND mmsg_sync_ops S01)
set_tests_properties(mmsg.S01 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.S02 COMMAND mmsg_sync_ops S02)
set_tests_properties(mmsg.S02 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.S03 COMMAND mmsg_sync_ops S03)
set_tests_properties(mmsg.S03 PROPERTIES TIMEOUT 10)

add_executable(mmsg_socket_view socket_view.cpp)
target_link_libraries(mmsg_socket_view PRIVATE mmsg::mmsg)
add_test(NAME mmsg.V01 COMMAND mmsg_socket_view V01)
set_tests_properties(mmsg.V01 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.V02 COMMAND mmsg_socket_view V02)
set_tests_properties(mmsg.V02 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.V03 COMMAND mmsg_socket_view V03)
set_tests_properties(mmsg.V03 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.V04 COMMAND mmsg_socket_view V04)
set_tests_properties(mmsg.V04 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.V05 COMMAND mmsg_socket_view V05)
set_tests_properties(mmsg.V05 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.V06 COMMAND mmsg_socket_view V06)
set_tests_properties(mmsg.V06 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.V07 COMMAND mmsg_socket_view V07)
set_tests_properties(mmsg.V07 PROPERTIES TIMEOUT 10)

add_executable(mmsg_flags_contract flags_contract.cpp)
target_link_libraries(mmsg_flags_contract PRIVATE mmsg::mmsg)
add_test(NAME mmsg.flags.view_sync COMMAND mmsg_flags_contract view_sync)
add_test(NAME mmsg.flags.view_async COMMAND mmsg_flags_contract view_async)
add_test(NAME mmsg.flags.composed COMMAND mmsg_flags_contract composed)
set_tests_properties(mmsg.flags.view_sync mmsg.flags.view_async mmsg.flags.composed
  PROPERTIES TIMEOUT 10)

add_executable(mmsg_tracking handler_tracking.cpp)
target_link_libraries(mmsg_tracking PRIVATE mmsg::mmsg)
target_compile_definitions(mmsg_tracking PRIVATE ASIO_ENABLE_HANDLER_TRACKING)
foreach(scenario normal immediate abandon)
  add_test(NAME mmsg.track.${scenario} COMMAND mmsg_tracking ${scenario})
  set_tests_properties(mmsg.track.${scenario} PROPERTIES TIMEOUT 10)
endforeach()

add_executable(mmsg_op_lifetime op_lifetime.cpp)
target_link_libraries(mmsg_op_lifetime PRIVATE mmsg::mmsg)
add_test(NAME mmsg.A01 COMMAND mmsg_op_lifetime A01)
set_tests_properties(mmsg.A01 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.A02 COMMAND mmsg_op_lifetime A02)
set_tests_properties(mmsg.A02 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.A03 COMMAND mmsg_op_lifetime A03)
set_tests_properties(mmsg.A03 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.A04 COMMAND mmsg_op_lifetime A04)
set_tests_properties(mmsg.A04 PROPERTIES TIMEOUT 10)

add_executable(mmsg_async_view async_view.cpp)
target_link_libraries(mmsg_async_view PRIVATE mmsg::mmsg)
add_test(NAME mmsg.U01 COMMAND mmsg_async_view U01)
set_tests_properties(mmsg.U01 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.U02 COMMAND mmsg_async_view U02)
set_tests_properties(mmsg.U02 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.U03 COMMAND mmsg_async_view U03)
set_tests_properties(mmsg.U03 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.U04 COMMAND mmsg_async_view U04)
set_tests_properties(mmsg.U04 PROPERTIES TIMEOUT 10)

add_executable(mmsg_udp_loopback udp_loopback.cpp)
target_link_libraries(mmsg_udp_loopback PRIVATE mmsg::mmsg)
add_test(NAME mmsg.J01 COMMAND mmsg_udp_loopback J01)
set_tests_properties(mmsg.J01 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.J02 COMMAND mmsg_udp_loopback J02)
set_tests_properties(mmsg.J02 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.J03 COMMAND mmsg_udp_loopback J03)
set_tests_properties(mmsg.J03 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.J04 COMMAND mmsg_udp_loopback J04)
set_tests_properties(mmsg.J04 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.J05 COMMAND mmsg_udp_loopback J05)
set_tests_properties(mmsg.J05 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.J06 COMMAND mmsg_udp_loopback J06)
set_tests_properties(mmsg.J06 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.J07 COMMAND mmsg_udp_loopback J07)
set_tests_properties(mmsg.J07 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.J08 COMMAND mmsg_udp_loopback J08)
set_tests_properties(mmsg.J08 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.J09 COMMAND mmsg_udp_loopback J09)
set_tests_properties(mmsg.J09 PROPERTIES TIMEOUT 10)

add_executable(mmsg_connected connected.cpp)
target_link_libraries(mmsg_connected PRIVATE mmsg::mmsg)
add_test(NAME mmsg.C01 COMMAND mmsg_connected C01)
set_tests_properties(mmsg.C01 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.C02 COMMAND mmsg_connected C02)
set_tests_properties(mmsg.C02 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.C03 COMMAND mmsg_connected C03)
set_tests_properties(mmsg.C03 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.C04 COMMAND mmsg_connected C04)
set_tests_properties(mmsg.C04 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.C05 COMMAND mmsg_connected C05)
set_tests_properties(mmsg.C05 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.C06 COMMAND mmsg_connected C06)
set_tests_properties(mmsg.C06 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.C07 COMMAND mmsg_connected C07)
set_tests_properties(mmsg.C07 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.C08 COMMAND mmsg_connected C08)
set_tests_properties(mmsg.C08 PROPERTIES TIMEOUT 10)

add_executable(mmsg_allocation_probe allocation_probe.cpp)
target_link_libraries(mmsg_allocation_probe PRIVATE mmsg::mmsg)
add_test(NAME mmsg.C09 COMMAND mmsg_allocation_probe C09)
set_tests_properties(mmsg.C09 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.FM01 COMMAND mmsg_allocation_probe FM01)
set_tests_properties(mmsg.FM01 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.FM02 COMMAND mmsg_allocation_probe FM02)
set_tests_properties(mmsg.FM02 PROPERTIES TIMEOUT 10)
add_test(NAME mmsg.FM03 COMMAND mmsg_allocation_probe FM03)
set_tests_properties(mmsg.FM03 PROPERTIES TIMEOUT 10)

add_executable(mmsg_tokens tokens.cpp)
target_link_libraries(mmsg_tokens PRIVATE mmsg::mmsg)
foreach(id T01 T02 T03 T04 T05 T06 T07 T08 T09 T10 T11)
  add_test(NAME mmsg.${id} COMMAND mmsg_tokens ${id})
  set_tests_properties(mmsg.${id} PROPERTIES TIMEOUT 10)
endforeach()

add_executable(mmsg_algorithms algorithms.cpp)
target_link_libraries(mmsg_algorithms PRIVATE mmsg::mmsg)
foreach(id G01 G02 G03 G04 G05 G06 G07 G08 G09 G10 G11 G12 G13)
  add_test(NAME mmsg.${id} COMMAND mmsg_algorithms ${id})
  set_tests_properties(mmsg.${id} PROPERTIES TIMEOUT 10)
endforeach()

# FI03: versioned-namespace build of the same algorithms source; the macro is
# PRIVATE to this target (never mixed into the default executable).
add_executable(mmsg_algorithms_versioned algorithms.cpp)
target_compile_definitions(mmsg_algorithms_versioned PRIVATE ASIO_ENABLE_VERSION_NAMESPACE)
target_link_libraries(mmsg_algorithms_versioned PRIVATE mmsg::mmsg)
add_test(NAME mmsg.G13.versioned COMMAND mmsg_algorithms_versioned G13)
set_tests_properties(mmsg.G13.versioned PROPERTIES TIMEOUT 10)

add_test(NAME mmsg.FM05 COMMAND mmsg_composed_loopback FM05)
set_tests_properties(mmsg.FM05 PROPERTIES TIMEOUT 10)

# G14: separate compilation — one TU includes the implementation entry.
add_executable(mmsg_separate_smoke separate_smoke.cpp)
target_compile_definitions(mmsg_separate_smoke PRIVATE ASIO_SEPARATE_COMPILATION)
target_link_libraries(mmsg_separate_smoke PRIVATE mmsg::mmsg)
add_test(NAME mmsg.G14 COMMAND mmsg_separate_smoke)
set_tests_properties(mmsg.G14 PROPERTIES TIMEOUT 10)

add_executable(mmsg_composed_loopback composed_loopback.cpp)
target_link_libraries(mmsg_composed_loopback PRIVATE mmsg::mmsg)
foreach(id Q01 Q02 Q03 Q04 Q05 Q06 Q07 Q08)
  add_test(NAME mmsg.${id} COMMAND mmsg_composed_loopback ${id})
  set_tests_properties(mmsg.${id} PROPERTIES TIMEOUT 30)
endforeach()

if(WIN32)
  add_executable(mmsg_windows_include_order windows_include_order.cpp)
  target_link_libraries(mmsg_windows_include_order PRIVATE mmsg::mmsg)
  add_test(NAME mmsg.port.win_headers COMMAND mmsg_windows_include_order)
  set_tests_properties(mmsg.port.win_headers PROPERTIES TIMEOUT 10)

  add_executable(mmsg_winsock_batch winsock_batch.cpp)
  target_link_libraries(mmsg_winsock_batch PRIVATE mmsg::mmsg)
  add_test(NAME mmsg.W01 COMMAND mmsg_winsock_batch W01)
  set_tests_properties(mmsg.W01 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.W02 COMMAND mmsg_winsock_batch W02)
  set_tests_properties(mmsg.W02 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.W03 COMMAND mmsg_winsock_batch W03)
  set_tests_properties(mmsg.W03 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.W04 COMMAND mmsg_winsock_batch W04)
  set_tests_properties(mmsg.W04 PROPERTIES TIMEOUT 10)

  add_executable(mmsg_iocp_ops iocp_ops.cpp)
  target_link_libraries(mmsg_iocp_ops PRIVATE mmsg::mmsg)
  add_test(NAME mmsg.I01 COMMAND mmsg_iocp_ops I01)
  set_tests_properties(mmsg.I01 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.I02 COMMAND mmsg_iocp_ops I02)
  set_tests_properties(mmsg.I02 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.I03 COMMAND mmsg_iocp_ops I03)
  set_tests_properties(mmsg.I03 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.I04 COMMAND mmsg_iocp_ops I04)
  set_tests_properties(mmsg.I04 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.I05 COMMAND mmsg_iocp_ops I05)
  set_tests_properties(mmsg.I05 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.I06 COMMAND mmsg_iocp_ops I06)
  set_tests_properties(mmsg.I06 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.I07 COMMAND mmsg_iocp_ops I07)
  set_tests_properties(mmsg.I07 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.I08 COMMAND mmsg_iocp_ops I08)
  set_tests_properties(mmsg.I08 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.I09 COMMAND mmsg_iocp_ops I09)
  set_tests_properties(mmsg.I09 PROPERTIES TIMEOUT 10)
elseif(CMAKE_SYSTEM_NAME MATCHES "Linux|Android")
  add_executable(mmsg_posix_batch posix_batch.cpp)
  target_link_libraries(mmsg_posix_batch PRIVATE mmsg::mmsg)
  add_test(NAME mmsg.P01 COMMAND mmsg_posix_batch P01)
  set_tests_properties(mmsg.P01 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.P02 COMMAND mmsg_posix_batch P02)
  set_tests_properties(mmsg.P02 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.P03 COMMAND mmsg_posix_batch P03)
  set_tests_properties(mmsg.P03 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.P04 COMMAND mmsg_posix_batch P04)
  set_tests_properties(mmsg.P04 PROPERTIES TIMEOUT 10)

  add_executable(mmsg_reactive_ops reactive_ops.cpp)
  target_link_libraries(mmsg_reactive_ops PRIVATE mmsg::mmsg)
  add_test(NAME mmsg.R01 COMMAND mmsg_reactive_ops R01)
  set_tests_properties(mmsg.R01 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.R02 COMMAND mmsg_reactive_ops R02)
  set_tests_properties(mmsg.R02 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.R03 COMMAND mmsg_reactive_ops R03)
  set_tests_properties(mmsg.R03 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.R04 COMMAND mmsg_reactive_ops R04)
  set_tests_properties(mmsg.R04 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.R05 COMMAND mmsg_reactive_ops R05)
  set_tests_properties(mmsg.R05 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.R06 COMMAND mmsg_reactive_ops R06)
  set_tests_properties(mmsg.R06 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.R07 COMMAND mmsg_reactive_ops R07)
  set_tests_properties(mmsg.R07 PROPERTIES TIMEOUT 10)
  add_test(NAME mmsg.R08 COMMAND mmsg_reactive_ops R08)
  set_tests_properties(mmsg.R08 PROPERTIES TIMEOUT 10)
endif()

# FX01-R2: rebuildable negative build tests. Each runs an isolated sub-build
# using the parent's generator/platform/toolset/instance/compiler/config/Asio
# path and C++20, and checks the failure happens at the expected stage for the
# expected reason.
# FX01-R3A: fx01_match_link() isolates the diagnosed target field (never the
# referrer, object path or project suffix), extracts the declared entity's
# qualified name and accepts it only when that entity starts with asio:: or
# mmsg:: (or is an Itanium-mangled asio/mmsg symbol). Shared by the real X04
# checks and the fixed-string self-checks; every sample is passed as one
# quoted argument so a literal ';' cannot split it.
set(MMSG_COMPILE_FAIL_DIR "${CMAKE_CURRENT_BINARY_DIR}/compile_fail_jobs")
file(MAKE_DIRECTORY "${MMSG_COMPILE_FAIL_DIR}")

configure_file("${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_common.cmake"
  "${MMSG_COMPILE_FAIL_DIR}/run_common.cmake" COPYONLY)

# B02: the platform gate must fail to compile when the backend is disabled.
# The child sub-build shares fx01_run_configure()/fx01_build() from
# run_common.cmake, so it follows the parent generator, platform/toolset/
# instance, compiler and configuration (including Release).
function(mmsg_add_compile_fail_test name define expected)
  set(fail_dir "${CMAKE_CURRENT_BINARY_DIR}/${name}")
  file(MAKE_DIRECTORY "${fail_dir}")
  file(WRITE "${fail_dir}/mmsg_b02_compile_fail.cpp"
    "#include <mmsg/detail/socket_service_bridge.hpp>\nint main() {}\n")
  file(WRITE "${fail_dir}/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.21)
project(mmsg_b02_compile_fail LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_executable(mmsg_b02_compile_fail mmsg_b02_compile_fail.cpp)
target_include_directories(mmsg_b02_compile_fail PRIVATE
  "${MMSG_INCLUDE_DIR}" "${ASIO_INCLUDE_DIR}")
target_compile_definitions(mmsg_b02_compile_fail PRIVATE
  ASIO_STANDALONE "${MMSG_FAIL_DEFINE}")
]=])
  configure_file("${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_backend_disabled.cmake"
    "${fail_dir}/run.cmake" COPYONLY)
  add_test(NAME "${name}"
    COMMAND "${CMAKE_COMMAND}"
      "-DCOMMON_SCRIPT=${MMSG_COMPILE_FAIL_DIR}/run_common.cmake"
      "-DSOURCE_DIR=${fail_dir}"
      "-DBUILD_DIR=${fail_dir}/build"
      "-DMMSG_INCLUDE_DIR=${PROJECT_SOURCE_DIR}/include"
      "-DASIO_INCLUDE_DIR=${MMSG_RESOLVED_ASIO_INCLUDE_DIR}"
      "-DMMSG_FAIL_DEFINE=${define}"
      "-DFAIL_DEFINE=${define}"
      "-DEXPECTED=${expected}"
      "-DCONFIG=$<CONFIG>"
      "-DGENERATOR=${CMAKE_GENERATOR}"
      "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
      "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
      "-DGENERATOR_INSTANCE=${CMAKE_GENERATOR_INSTANCE}"
      "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
      "-DCXX_COMPILER_ID=${CMAKE_CXX_COMPILER_ID}"
      "-DCXX_COMPILER_VERSION=${CMAKE_CXX_COMPILER_VERSION}"
      "-DTOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}"
      "-DIS_MULTI_CONFIG=$<BOOL:${CMAKE_CONFIGURATION_TYPES}>"
      -P "${fail_dir}/run.cmake")
  set_tests_properties("${name}" PROPERTIES TIMEOUT 120)
  set_property(TEST "${name}" APPEND PROPERTY LABELS negative)
endfunction()

if(WIN32)
  mmsg_add_compile_fail_test(mmsg.B02.compile_fail_disable_iocp
    ASIO_DISABLE_IOCP "requires IOCP")
elseif(CMAKE_SYSTEM_NAME MATCHES "Linux|Android")
  mmsg_add_compile_fail_test(mmsg.B02.compile_fail_disable_epoll
    ASIO_DISABLE_EPOLL "requires the epoll reactor")
endif()

configure_file("${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_asio_version.cmake"
  "${MMSG_COMPILE_FAIL_DIR}/run_asio_version.cmake" COPYONLY)

foreach(case IN ITEMS old new)
  add_test(NAME "mmsg.port.asio_${case}"
    COMMAND "${CMAKE_COMMAND}"
      "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/compile_fail"
      "-DBUILD_DIR=${MMSG_COMPILE_FAIL_DIR}/asio_${case}/build"
      "-DMMSG_INCLUDE_DIR=${PROJECT_SOURCE_DIR}/include"
      "-DASIO_INCLUDE_DIR=${MMSG_RESOLVED_ASIO_INCLUDE_DIR}"
      "-DMMSG_FAIL_KIND=asio_version"
      "-DASIO_VERSION_CASE=${case}"
      "-DCONFIG=$<CONFIG>"
      "-DGENERATOR=${CMAKE_GENERATOR}"
      "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
      "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
      "-DGENERATOR_INSTANCE=${CMAKE_GENERATOR_INSTANCE}"
      "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
      "-DCXX_COMPILER_ID=${CMAKE_CXX_COMPILER_ID}"
      "-DCXX_COMPILER_VERSION=${CMAKE_CXX_COMPILER_VERSION}"
      "-DTOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}"
      "-DIS_MULTI_CONFIG=$<BOOL:${CMAKE_CONFIGURATION_TYPES}>"
      -P "${MMSG_COMPILE_FAIL_DIR}/run_asio_version.cmake")
  set_tests_properties("mmsg.port.asio_${case}" PROPERTIES
    LABELS negative TIMEOUT 120)
endforeach()

# ---- G14: header-only configuration must reject <mmsg/impl/src.hpp> ----
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_header_only_src.cmake"
  "${MMSG_COMPILE_FAIL_DIR}/run_header_only_src.cmake" COPYONLY)

add_test(NAME mmsg.G14.reject_header_only_src
  COMMAND "${CMAKE_COMMAND}"
    "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/compile_fail"
    "-DBUILD_DIR=${MMSG_COMPILE_FAIL_DIR}/header_only_src/build"
    "-DMMSG_INCLUDE_DIR=${PROJECT_SOURCE_DIR}/include"
    "-DASIO_INCLUDE_DIR=${MMSG_RESOLVED_ASIO_INCLUDE_DIR}"
    "-DCONSUMER_DIR=${CMAKE_CURRENT_SOURCE_DIR}/consumer"
    "-DTESTS_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DMMSG_FAIL_KIND=header_only_src"
    "-DCONFIG=$<CONFIG>"
    "-DGENERATOR=${CMAKE_GENERATOR}"
    "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
    "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
    "-DGENERATOR_INSTANCE=${CMAKE_GENERATOR_INSTANCE}"
    "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
    "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
    "-DCXX_COMPILER_ID=${CMAKE_CXX_COMPILER_ID}"
    "-DCXX_COMPILER_VERSION=${CMAKE_CXX_COMPILER_VERSION}"
    "-DTOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}"
    "-DIS_MULTI_CONFIG=$<BOOL:${CMAKE_CONFIGURATION_TYPES}>"
    -P "${MMSG_COMPILE_FAIL_DIR}/run_header_only_src.cmake")
set_tests_properties(mmsg.G14.reject_header_only_src PROPERTIES TIMEOUT 120)

# ---- X04: separate compilation missing the implementation TU must fail to link ----
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_missing_src.cmake"
  "${MMSG_COMPILE_FAIL_DIR}/run_missing_src.cmake" COPYONLY)

add_test(NAME mmsg.X04.reject_missing_src
  COMMAND "${CMAKE_COMMAND}"
    "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/compile_fail"
    "-DBUILD_DIR=${MMSG_COMPILE_FAIL_DIR}/missing_src/build"
    "-DMMSG_INCLUDE_DIR=${PROJECT_SOURCE_DIR}/include"
    "-DASIO_INCLUDE_DIR=${MMSG_RESOLVED_ASIO_INCLUDE_DIR}"
    "-DCONSUMER_DIR=${CMAKE_CURRENT_SOURCE_DIR}/consumer"
    "-DTESTS_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DMMSG_FAIL_KIND=missing_src"
    "-DCONFIG=$<CONFIG>"
    "-DGENERATOR=${CMAKE_GENERATOR}"
    "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
    "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
    "-DGENERATOR_INSTANCE=${CMAKE_GENERATOR_INSTANCE}"
    "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
    "-DCXX_COMPILER_ID=${CMAKE_CXX_COMPILER_ID}"
    "-DCXX_COMPILER_VERSION=${CMAKE_CXX_COMPILER_VERSION}"
    "-DTOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}"
    "-DIS_MULTI_CONFIG=$<BOOL:${CMAKE_CONFIGURATION_TYPES}>"
    -P "${MMSG_COMPILE_FAIL_DIR}/run_missing_src.cmake")
set_tests_properties(mmsg.X04.reject_missing_src PROPERTIES TIMEOUT 120)

# ---- X04: duplicate implementation TU must fail to link ----
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_duplicate_src.cmake"
  "${MMSG_COMPILE_FAIL_DIR}/run_duplicate_src.cmake" COPYONLY)

add_test(NAME mmsg.X04.reject_duplicate_src
  COMMAND "${CMAKE_COMMAND}"
    "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/compile_fail"
    "-DBUILD_DIR=${MMSG_COMPILE_FAIL_DIR}/duplicate_src/build"
    "-DMMSG_INCLUDE_DIR=${PROJECT_SOURCE_DIR}/include"
    "-DASIO_INCLUDE_DIR=${MMSG_RESOLVED_ASIO_INCLUDE_DIR}"
    "-DCONSUMER_DIR=${CMAKE_CURRENT_SOURCE_DIR}/consumer"
    "-DTESTS_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DMMSG_FAIL_KIND=duplicate_src"
    "-DCONFIG=$<CONFIG>"
    "-DGENERATOR=${CMAKE_GENERATOR}"
    "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
    "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
    "-DGENERATOR_INSTANCE=${CMAKE_GENERATOR_INSTANCE}"
    "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
    "-DCXX_COMPILER_ID=${CMAKE_CXX_COMPILER_ID}"
    "-DCXX_COMPILER_VERSION=${CMAKE_CXX_COMPILER_VERSION}"
    "-DTOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}"
    "-DIS_MULTI_CONFIG=$<BOOL:${CMAKE_CONFIGURATION_TYPES}>"
    -P "${MMSG_COMPILE_FAIL_DIR}/run_duplicate_src.cmake")
set_tests_properties(mmsg.X04.reject_duplicate_src PROPERTIES TIMEOUT 120)

# CM04: labels for the existing tests (no duplicate registrations).
#   smoke    - the descriptor smoke (already labelled above, kept once) plus
#              the real batch async loopback J01, composed-loopback Q05 and
#              the separate-compilation positive control G14.
#   stress   - only the two long-running composed-loopback cases Q06 and Q08.
#   negative - the backend-disabled B02 compile-fail (labelled in
#              mmsg_add_compile_fail_test) and the three G14/X04 compile-fail
#              tests; the positive mmsg.B02 and mmsg.G14 are not included.
set_property(TEST
  mmsg.J01
  mmsg.Q05
  mmsg.G14
  APPEND PROPERTY LABELS smoke)
set_property(TEST
  mmsg.Q06
  mmsg.Q08
  APPEND PROPERTY LABELS stress)
set_property(TEST
  mmsg.G14.reject_header_only_src
  mmsg.X04.reject_missing_src
  mmsg.X04.reject_duplicate_src
  APPEND PROPERTY LABELS negative)

# CM05: repeatable consumer-matrix target. Only in top-level test builds for
# native Windows/Linux (never Android cross builds), not part of ALL and not
# registered as a parent CTest. Each invocation creates a new run directory.
if((WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux") AND NOT CMAKE_CROSSCOMPILING)
  add_subdirectory(modes)
  get_property(mmsg_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)

  if(MMSG_INSTALL)
    add_custom_target(mmsg_check_installed
      COMMAND "${CMAKE_COMMAND}"
        "-DPARENT_BUILD_DIR=${PROJECT_BINARY_DIR}"
        "-DMATRIX_ROOT=${CMAKE_CURRENT_BINARY_DIR}/installed-matrix"
        "-DCONFIG=$<CONFIG>"
        "-DGENERATOR=${CMAKE_GENERATOR}"
        "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
        "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
        "-DGENERATOR_INSTANCE=${CMAKE_GENERATOR_INSTANCE}"
        "-DIS_MULTI_CONFIG=${mmsg_multi_config}"
        "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
        "-DPACKAGE_VERSION=${PROJECT_VERSION}"
        "-DINSTALL_INCLUDE_DIR=${CMAKE_INSTALL_INCLUDEDIR}"
        "-DINSTALL_PACKAGE_DIR=${mmsg_cmake_dir}"
        "-DASIO_INCLUDE_DIR=${MMSG_RESOLVED_ASIO_INCLUDE_DIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_installed.cmake"
      VERBATIM)
  endif()

  add_custom_target(mmsg_check_consumers
    COMMAND "${CMAKE_COMMAND}"
      "-DMATRIX_ROOT=${CMAKE_CURRENT_BINARY_DIR}/consumer-matrix"
      "-DCONFIG=$<CONFIG>"
      "-DGENERATOR=${CMAKE_GENERATOR}"
      "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
      "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
      "-DGENERATOR_INSTANCE=${CMAKE_GENERATOR_INSTANCE}"
      "-DIS_MULTI_CONFIG=${mmsg_multi_config}"
      "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
      "-DMMSG_INSTALL=${MMSG_INSTALL}"
      "-DMMSG_RESOLVED_ASIO_INCLUDE_DIR=${MMSG_RESOLVED_ASIO_INCLUDE_DIR}"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/run_consumer_matrix.cmake"
    VERBATIM)
  if(MMSG_INSTALL)
    add_dependencies(mmsg_check_consumers mmsg_check_installed)
  endif()
endif()
add_library(mmsg_headers OBJECT
  headers/version.cpp
  headers/mmsg_types.cpp
  headers/mmsg_socket_view.cpp
  headers/sendmmsg.cpp
  headers/recvmmsg.cpp
  headers/mmsg.cpp)
target_link_libraries(mmsg_headers PRIVATE mmsg::mmsg)

get_property(mmsg_test_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(target IN LISTS mmsg_test_targets)
  get_target_property(type ${target} TYPE)
  if(type STREQUAL "EXECUTABLE" OR type STREQUAL "OBJECT_LIBRARY")
    mmsg_project_warnings(${target})
    mmsg_test_sanitizers(${target})
  endif()
endforeach()
