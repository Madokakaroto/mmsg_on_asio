cmake_minimum_required(VERSION 3.21)
project(mmsg_on_asio VERSION 0.1.0 LANGUAGES CXX)

set(MMSG_ASIO_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/asio/include"
    CACHE PATH "Standalone Asio include directory (contains asio.hpp)")
if(NOT EXISTS "${MMSG_ASIO_INCLUDE_DIR}/asio/version.hpp")
  message(FATAL_ERROR
    "Standalone Asio not found. Run git submodule update --init third_party/asio "
    "or set MMSG_ASIO_INCLUDE_DIR.")
endif()

find_package(Threads REQUIRED)
add_library(mmsg_on_asio INTERFACE)
add_library(mmsg::mmsg ALIAS mmsg_on_asio)
target_compile_features(mmsg_on_asio INTERFACE cxx_std_20)
target_compile_definitions(mmsg_on_asio INTERFACE ASIO_STANDALONE)
target_include_directories(mmsg_on_asio INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_include_directories(mmsg_on_asio SYSTEM INTERFACE "${MMSG_ASIO_INCLUDE_DIR}")
target_link_libraries(mmsg_on_asio INTERFACE Threads::Threads)
if(WIN32)
  target_link_libraries(mmsg_on_asio INTERFACE ws2_32 mswsock)
endif()

if(PROJECT_IS_TOP_LEVEL)
  include(CTest)
  if(BUILD_TESTING)
    add_subdirectory(tests)
  endif()
endif()
