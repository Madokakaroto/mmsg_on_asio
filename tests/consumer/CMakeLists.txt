cmake_minimum_required(VERSION 3.21)
project(mmsg_consumer LANGUAGES CXX)

if(TEST_CXX_COMPILER)
  file(REAL_PATH "${CMAKE_CXX_COMPILER}" child_compiler)
  file(REAL_PATH "${TEST_CXX_COMPILER}" parent_compiler)
  if(NOT child_compiler STREQUAL parent_compiler)
    message(FATAL_ERROR "Consumer compiler ${child_compiler} differs from ${parent_compiler}")
  endif()
endif()

include(CTest)
set(parent_testing "${BUILD_TESTING}")
set(CMAKE_CXX_STANDARD 17)
add_subdirectory(../.. mmsg)
# FX02: the parent must keep C++17 and its BUILD_TESTING switch, and the
# subproject must not leak tests or extra targets into this consumer project.
get_property(mmsg_targets DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/mmsg"
  PROPERTY BUILDSYSTEM_TARGETS)
get_property(mmsg_subdirs DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/mmsg"
  PROPERTY SUBDIRECTORIES)
if(TARGET mmsg_descriptor_smoke OR NOT CMAKE_CXX_STANDARD EQUAL 17
    OR NOT "${BUILD_TESTING}" STREQUAL "${parent_testing}"
    OR NOT "${mmsg_targets}" STREQUAL "mmsg_on_asio"
    OR mmsg_subdirs)
  message(FATAL_ERROR
    "mmsg_on_asio changed the parent project or leaked targets/tests: "
    "targets=${mmsg_targets} subdirs=${mmsg_subdirs}")
endif()

# X01/X02: the consumer target spans two TUs, one per exercise function.
# Note: `consumer.loopback` is a duplicate default-mode (header-only) smoke; the
# two independent build modes are `consumer.header_only` and
# `consumer.separate`. Do not count the three processes as three modes.
add_executable(consumer
  main.cpp
  ../mmsg_instantiations.cpp
  ../composed_instantiations.cpp)
target_link_libraries(consumer PRIVATE mmsg::mmsg)
if(BUILD_TESTING)
  add_test(NAME consumer.loopback COMMAND consumer)
  set_tests_properties(consumer.loopback PROPERTIES TIMEOUT 10)
endif()

# X03: header-only multi-TU consumer (no src.cpp).
add_executable(consumer_header_only
  main.cpp
  ../mmsg_instantiations.cpp
  ../composed_instantiations.cpp)
target_link_libraries(consumer_header_only PRIVATE mmsg::mmsg)
if(BUILD_TESTING)
  add_test(NAME consumer.header_only COMMAND consumer_header_only)
  set_tests_properties(consumer.header_only PROPERTIES TIMEOUT 10)
endif()

# X04: separate-compilation consumer — same sources plus the single
# implementation TU, with ASIO_SEPARATE_COMPILATION defined consistently.
add_executable(consumer_separate
  main.cpp
  ../mmsg_instantiations.cpp
  ../composed_instantiations.cpp
  src.cpp)
target_compile_definitions(consumer_separate PRIVATE ASIO_SEPARATE_COMPILATION)
target_link_libraries(consumer_separate PRIVATE mmsg::mmsg)
if(BUILD_TESTING)
  add_test(NAME consumer.separate COMMAND consumer_separate)
  set_tests_properties(consumer.separate PROPERTIES TIMEOUT 10)
endif()
