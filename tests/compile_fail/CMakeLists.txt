cmake_minimum_required(VERSION 3.21)
project(mmsg_compile_fail LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Threads REQUIRED)

if(MMSG_FAIL_KIND STREQUAL "asio_version")
  foreach(case IN ITEMS old new)
    if(case STREQUAL "old")
      set(version 103801)
    else()
      set(version 103803)
    endif()
    foreach(suffix IN ITEMS default allow)
      set(target asio_${case}_${suffix})
      add_library(${target} OBJECT asio_version.cpp)
      target_include_directories(${target} PRIVATE "${MMSG_INCLUDE_DIR}")
      target_include_directories(${target} SYSTEM PRIVATE "${ASIO_INCLUDE_DIR}")
      target_compile_definitions(${target} PRIVATE
        ASIO_STANDALONE "MMSG_TEST_ASIO_VERSION=${version}")
      if(suffix STREQUAL "allow")
        target_compile_definitions(${target} PRIVATE
          ASIO_MMSG_ALLOW_UNVALIDATED_ASIO)
      endif()
    endforeach()
  endforeach()
elseif(MMSG_FAIL_KIND STREQUAL "header_only_src")
  add_executable(header_only_src header_only_src.cpp)
  target_include_directories(header_only_src PRIVATE
    "${MMSG_INCLUDE_DIR}" "${ASIO_INCLUDE_DIR}")
  target_compile_definitions(header_only_src PRIVATE ASIO_STANDALONE)
elseif(MMSG_FAIL_KIND STREQUAL "missing_src")
  # Compile the real consumer sources into an object library first so the
  # test can confirm every user TU compiles and only the link step fails.
  add_library(user_objs OBJECT
    "${CONSUMER_DIR}/main.cpp"
    "${TESTS_DIR}/mmsg_instantiations.cpp"
    "${TESTS_DIR}/composed_instantiations.cpp")
  target_include_directories(user_objs PRIVATE
    "${MMSG_INCLUDE_DIR}" "${ASIO_INCLUDE_DIR}")
  target_compile_definitions(user_objs PRIVATE
    ASIO_STANDALONE ASIO_SEPARATE_COMPILATION)

  # Negative: link without the single implementation TU (src.cpp).
  add_executable(missing_src $<TARGET_OBJECTS:user_objs>)
  target_link_libraries(missing_src PRIVATE Threads::Threads)
  if(WIN32)
    target_link_libraries(missing_src PRIVATE ws2_32 mswsock)
  endif()

  # Positive control: the same objects plus the implementation TU link and run.
  add_library(impl_obj OBJECT "${CONSUMER_DIR}/src.cpp")
  target_include_directories(impl_obj PRIVATE
    "${MMSG_INCLUDE_DIR}" "${ASIO_INCLUDE_DIR}")
  target_compile_definitions(impl_obj PRIVATE
    ASIO_STANDALONE ASIO_SEPARATE_COMPILATION)
  add_executable(with_src $<TARGET_OBJECTS:user_objs> $<TARGET_OBJECTS:impl_obj>)
  target_link_libraries(with_src PRIVATE Threads::Threads)
  if(WIN32)
    target_link_libraries(with_src PRIVATE ws2_32 mswsock)
  endif()
  enable_testing()
  add_test(NAME with_src COMMAND with_src)
elseif(MMSG_FAIL_KIND STREQUAL "duplicate_src")
  # Compile the real consumer sources into an object library; the same user
  # objects are used for the duplicate-implementation link.
  add_library(user_objs OBJECT
    "${CONSUMER_DIR}/main.cpp"
    "${TESTS_DIR}/mmsg_instantiations.cpp"
    "${TESTS_DIR}/composed_instantiations.cpp")
  target_include_directories(user_objs PRIVATE
    "${MMSG_INCLUDE_DIR}" "${ASIO_INCLUDE_DIR}")
  target_compile_definitions(user_objs PRIVATE
    ASIO_STANDALONE ASIO_SEPARATE_COMPILATION)

  # Two implementation TUs with different file names and identical macros.
  add_library(impl_obj OBJECT "${CONSUMER_DIR}/src.cpp")
  target_include_directories(impl_obj PRIVATE
    "${MMSG_INCLUDE_DIR}" "${ASIO_INCLUDE_DIR}")
  target_compile_definitions(impl_obj PRIVATE
    ASIO_STANDALONE ASIO_SEPARATE_COMPILATION)

  add_library(impl_dup_obj OBJECT "${CMAKE_CURRENT_SOURCE_DIR}/duplicate_src.cpp")
  target_include_directories(impl_dup_obj PRIVATE
    "${MMSG_INCLUDE_DIR}" "${ASIO_INCLUDE_DIR}")
  target_compile_definitions(impl_dup_obj PRIVATE
    ASIO_STANDALONE ASIO_SEPARATE_COMPILATION)

  # Negative: linking both implementation objects must fail with a duplicate
  # definition of a concrete Asio/mmsg implementation symbol.
  add_executable(duplicate_src
    $<TARGET_OBJECTS:user_objs>
    $<TARGET_OBJECTS:impl_obj>
    $<TARGET_OBJECTS:impl_dup_obj>)
  target_link_libraries(duplicate_src PRIVATE Threads::Threads)
  if(WIN32)
    target_link_libraries(duplicate_src PRIVATE ws2_32 mswsock)
  endif()
else()
  message(FATAL_ERROR
    "MMSG_FAIL_KIND must be asio_version, header_only_src, missing_src or duplicate_src")
endif()
