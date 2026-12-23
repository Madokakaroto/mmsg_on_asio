cmake_minimum_required(VERSION 3.21)
project(mmsg_on_asio VERSION 1.0.0 LANGUAGES CXX)

include(cmake/MmsgAsio.cmake)
set(mmsg_requested_asio "${MMSG_ASIO_INCLUDE_DIR}")
if(DEFINED CACHE{MMSG_ASIO_AUTO_INCLUDE_DIR} AND
    mmsg_requested_asio STREQUAL "$CACHE{MMSG_ASIO_AUTO_INCLUDE_DIR}" AND
    mmsg_requested_asio STREQUAL "$CACHE{MMSG_ASIO_INCLUDE_DIR}")
  set(mmsg_requested_asio "")
endif()
mmsg_select_asio("${mmsg_requested_asio}" mmsg_asio_path mmsg_asio_target mmsg_asio_error)
if(mmsg_asio_error)
  message(FATAL_ERROR "${mmsg_asio_error}")
endif()

if(mmsg_asio_target)
  if(DEFINED CACHE{MMSG_ASIO_AUTO_INCLUDE_DIR} AND
      "$CACHE{MMSG_ASIO_INCLUDE_DIR}" STREQUAL "$CACHE{MMSG_ASIO_AUTO_INCLUDE_DIR}")
    unset(MMSG_ASIO_INCLUDE_DIR CACHE)
  endif()
  unset(MMSG_ASIO_AUTO_INCLUDE_DIR CACHE)
  message(STATUS "mmsg_on_asio uses ${mmsg_asio_target}")
else()
  if(mmsg_requested_asio STREQUAL "")
    set(mmsg_asio_path "${CMAKE_CURRENT_SOURCE_DIR}/third_party/asio/include")
    if(NOT EXISTS "${mmsg_asio_path}/asio.hpp" OR
        NOT EXISTS "${mmsg_asio_path}/asio/version.hpp")
      message(FATAL_ERROR
        "Standalone Asio not found. Run git submodule update --init third_party/asio, "
        "set MMSG_ASIO_INCLUDE_DIR, or provide an Asio target.")
    endif()
    set(MMSG_ASIO_INCLUDE_DIR "${mmsg_asio_path}" CACHE PATH
      "Standalone Asio include directory (contains asio.hpp)" FORCE)
    set(MMSG_ASIO_AUTO_INCLUDE_DIR "${mmsg_asio_path}" CACHE INTERNAL
      "Last automatically selected mmsg_on_asio Asio include directory")
  else()
    set(MMSG_ASIO_INCLUDE_DIR "${mmsg_asio_path}" CACHE PATH
      "Standalone Asio include directory (contains asio.hpp)")
    unset(MMSG_ASIO_AUTO_INCLUDE_DIR CACHE)
  endif()
  set(MMSG_ASIO_INCLUDE_DIR "${mmsg_asio_path}")
  message(STATUS "mmsg_on_asio uses Asio headers at ${mmsg_asio_path}")
endif()

find_package(Threads REQUIRED)
option(MMSG_INSTALL "Enable mmsg_on_asio installation" ${PROJECT_IS_TOP_LEVEL})
if(MMSG_INSTALL)
  include(GNUInstallDirs)
endif()

add_library(mmsg_on_asio INTERFACE)
add_library(mmsg::mmsg ALIAS mmsg_on_asio)
set_target_properties(mmsg_on_asio PROPERTIES EXPORT_NAME mmsg)
target_compile_features(mmsg_on_asio INTERFACE cxx_std_20)
target_compile_definitions(mmsg_on_asio INTERFACE ASIO_STANDALONE)
target_include_directories(mmsg_on_asio INTERFACE
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
if(mmsg_asio_target)
  target_link_libraries(mmsg_on_asio INTERFACE "$<BUILD_INTERFACE:${mmsg_asio_target}>")
else()
  target_include_directories(mmsg_on_asio SYSTEM INTERFACE
    "$<BUILD_INTERFACE:${mmsg_asio_path}>")
endif()
target_link_libraries(mmsg_on_asio INTERFACE Threads::Threads)
if(WIN32)
  target_link_libraries(mmsg_on_asio INTERFACE ws2_32 mswsock)
endif()

if(MMSG_INSTALL)
  target_include_directories(mmsg_on_asio INTERFACE
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
  set(mmsg_cmake_dir "${CMAKE_INSTALL_LIBDIR}/cmake/mmsg_on_asio")
  install(DIRECTORY include/mmsg DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    FILES_MATCHING PATTERN "*.hpp" PATTERN "*.ipp")
  install(FILES LICENSE NOTICE DESTINATION "${CMAKE_INSTALL_DATADIR}/mmsg_on_asio")
  install(TARGETS mmsg_on_asio EXPORT mmsg_on_asioTargets)
  install(EXPORT mmsg_on_asioTargets NAMESPACE mmsg:: DESTINATION "${mmsg_cmake_dir}")

  include(CMakePackageConfigHelpers)
  configure_package_config_file(cmake/mmsg_on_asioConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/mmsg_on_asioConfig.cmake"
    INSTALL_DESTINATION "${mmsg_cmake_dir}")
  write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/mmsg_on_asioConfigVersion.cmake"
    COMPATIBILITY SameMajorVersion ARCH_INDEPENDENT)
  install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/mmsg_on_asioConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/mmsg_on_asioConfigVersion.cmake"
    cmake/MmsgAsio.cmake
    DESTINATION "${mmsg_cmake_dir}")
endif()

if(PROJECT_IS_TOP_LEVEL)
  get_property(mmsg_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
  if(mmsg_multi_config AND DEFINED CMAKE_BUILD_TYPE)
    if(NOT CMAKE_BUILD_TYPE IN_LIST CMAKE_CONFIGURATION_TYPES)
      message(FATAL_ERROR
        "CMAKE_BUILD_TYPE '${CMAKE_BUILD_TYPE}' is not in the available "
        "configurations: ${CMAKE_CONFIGURATION_TYPES}")
    endif()
    message(STATUS
      "CMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE} is available. Select the actual "
      "configuration with cmake --build --config or ctest -C.")
  endif()
  option(MMSG_STRICT_WARNINGS "Treat project build warnings as errors" OFF)
  option(MMSG_BUILD_EXAMPLES "Build the mmsg_on_asio examples" OFF)
  option(MMSG_BUILD_BENCHMARKS "Build the mmsg_on_asio receive benchmark" OFF)
  include(cmake/MmsgWarnings.cmake)
  include(CTest)
  include(cmake/MmsgSanitizers.cmake)
  if(BUILD_TESTING)
    if(NOT mmsg_asio_path)
      message(FATAL_ERROR
        "The mmsg_on_asio test fixtures require MMSG_ASIO_INCLUDE_DIR. "
        "Set it to the standalone Asio 1.38.2 include directory.")
    endif()
    add_subdirectory(tests)
  endif()
  if(MMSG_BUILD_EXAMPLES)
    add_subdirectory(examples)
  endif()
  if(MMSG_BUILD_BENCHMARKS)
    add_subdirectory(benchmarks)
  endif()
endif()
