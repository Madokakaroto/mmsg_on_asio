# Select exception flags per target within the mode test directory. CMake's
# default /EHsc would otherwise conflict with the noeh compiler switch.
if(MSVC)
  string(REGEX REPLACE "(^|[ \t])[-/]EH[^ \t]*" "\\1"
    CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
endif()

add_executable(mmsg_mode_oom allocation_failure.cpp)
target_link_libraries(mmsg_mode_oom PRIVATE mmsg::mmsg)
add_test(NAME mmsg.mode.oom COMMAND mmsg_mode_oom)
set_tests_properties(mmsg.mode.oom PROPERTIES LABELS modes TIMEOUT 15)

add_executable(mmsg_mode_rollback slot_failure.cpp)
target_link_libraries(mmsg_mode_rollback PRIVATE mmsg::mmsg)
add_test(NAME mmsg.mode.rollback COMMAND mmsg_mode_rollback)
set_tests_properties(mmsg.mode.rollback PROPERTIES LABELS modes TIMEOUT 15)

function(mmsg_configure_mode target mode exceptions)
  target_compile_definitions(${target} PRIVATE MMSG_TEST_MODE_${mode})
  if(mode STREQUAL "S")
    target_compile_definitions(${target} PRIVATE ASIO_SEPARATE_COMPILATION)
  elseif(mode STREQUAL "D")
    target_compile_definitions(${target} PRIVATE ASIO_DYN_LINK)
  endif()
  if(exceptions STREQUAL "noeh")
    target_compile_definitions(${target} PRIVATE
      ASIO_NO_EXCEPTIONS MMSG_TEST_NO_EXCEPTIONS)
    if(MSVC)
      target_compile_definitions(${target} PRIVATE _HAS_EXCEPTIONS=0)
      target_compile_options(${target} PRIVATE /EHs-c-)
    else()
      target_compile_options(${target} PRIVATE -fno-exceptions)
    endif()
  elseif(MSVC)
    target_compile_options(${target} PRIVATE /EHsc)
  endif()
endfunction()

function(mmsg_add_mode_test mode exceptions)
  set(target mmsg_mode_${mode}_${exceptions})
  add_executable(${target} mode_main.cpp mode_io.cpp mode_await.cpp)
  target_link_libraries(${target} PRIVATE mmsg::mmsg)
  mmsg_configure_mode(${target} ${mode} ${exceptions})
  add_test(NAME mmsg.mode.${mode}.${exceptions} COMMAND ${target})
  set_tests_properties(mmsg.mode.${mode}.${exceptions}
    PROPERTIES LABELS modes TIMEOUT 15)
endfunction()

mmsg_add_mode_test(H eh)
mmsg_add_mode_test(H noeh)

if(MSVC)
  target_compile_options(mmsg_mode_oom PRIVATE /EHsc)
  target_compile_options(mmsg_mode_rollback PRIVATE /EHsc)
endif()

foreach(exceptions eh noeh)
  set(asio_provider mmsg_mode_S_${exceptions}_asio)
  set(extension_provider mmsg_mode_S_${exceptions}_extension)
  add_library(${asio_provider} OBJECT asio_source.cpp)
  add_library(${extension_provider} OBJECT mmsg_source.cpp)
  foreach(provider IN ITEMS ${asio_provider} ${extension_provider})
    target_link_libraries(${provider} PRIVATE mmsg::mmsg)
    mmsg_configure_mode(${provider} S ${exceptions})
  endforeach()

  mmsg_add_mode_test(S ${exceptions})
  target_sources(mmsg_mode_S_${exceptions} PRIVATE
    $<TARGET_OBJECTS:${asio_provider}>
    $<TARGET_OBJECTS:${extension_provider}>)
endforeach()

add_executable(mmsg_mode_split
  ../consumer/main.cpp
  ../mmsg_instantiations.cpp
  ../composed_instantiations.cpp
  $<TARGET_OBJECTS:mmsg_mode_S_eh_asio>
  $<TARGET_OBJECTS:mmsg_mode_S_eh_extension>)
target_link_libraries(mmsg_mode_split PRIVATE mmsg::mmsg)
mmsg_configure_mode(mmsg_mode_split S eh)
add_test(NAME mmsg.mode.split COMMAND mmsg_mode_split)
set_tests_properties(mmsg.mode.split PROPERTIES LABELS modes TIMEOUT 15)

foreach(exceptions eh noeh)
  set(provider mmsg_mode_D_${exceptions}_provider)
  add_library(${provider} SHARED shared_source.cpp)
  target_link_libraries(${provider} PRIVATE mmsg::mmsg)
  mmsg_configure_mode(${provider} D ${exceptions})

  mmsg_add_mode_test(D ${exceptions})
  target_link_libraries(mmsg_mode_D_${exceptions} PRIVATE ${provider})
endforeach()

get_property(mmsg_mode_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(target IN LISTS mmsg_mode_targets)
  mmsg_project_warnings(${target})
  mmsg_test_sanitizers(${target})
endforeach()
