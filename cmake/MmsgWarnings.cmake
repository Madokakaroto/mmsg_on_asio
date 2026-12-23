function(mmsg_project_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /utf-8)
    if(WIN32)
      target_compile_options(${target} PRIVATE
        "/FI${CMAKE_CURRENT_FUNCTION_LIST_DIR}/MmsgWindowsTarget.hpp")
    endif()
    if(MMSG_STRICT_WARNINGS)
      target_compile_options(${target} PRIVATE /W4 /permissive- /WX)
    endif()
  elseif(MMSG_STRICT_WARNINGS AND
      CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
    target_compile_options(${target} PRIVATE
      -Wall -Wextra -Wpedantic -Wconversion -Werror)
  endif()
endfunction()
