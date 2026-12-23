# Writes a stage log containing the exact command, exit code and full output.
function(fx01_write_stage_log path cmd_text result out_text)
  file(WRITE "${path}"
    "COMMAND: ${cmd_text}\nEXIT_CODE: ${result}\n--- OUTPUT ---\n${out_text}\n")
endfunction()

# FX01-R4A: strict explicit mapping from the complete diagnosed target field
# (return type, calling convention, qualified name and parameters exactly as
# printed by the linker) to its qualified entity name. Only fields that have
# been verified against real R3b link logs or the fixed self-check controls are
# listed; no token guessing, template parsing or namespace-prefix fallback.
function(fx01_known_entity field out_entity out_ok)
  set(entity "")
  set(ok FALSE)
  if(field STREQUAL "class std::error_category const & __cdecl asio::system_category(void)")
    set(entity "asio::system_category")
    set(ok TRUE)
  elseif(field STREQUAL "bool __cdecl asio::ip::operator==(class asio::ip::address const &,class asio::ip::address const &)")
    set(entity "asio::ip::operator==")
    set(ok TRUE)
  elseif(field STREQUAL "unsigned long __cdecl asio::detail::win_tss_ptr_create(void)")
    set(entity "asio::detail::win_tss_ptr_create")
    set(ok TRUE)
  elseif(field STREQUAL "public: __cdecl asio::ip::address::address(class asio::ip::address &&)")
    set(entity "asio::ip::address::address")
    set(ok TRUE)
  elseif(field STREQUAL "asio::error::get_netdb_category()")
    set(entity "asio::error::get_netdb_category")
    set(ok TRUE)
  elseif(field STREQUAL "asio::any_completion_executor::any_completion_executor(asio::any_completion_executor&&)")
    set(entity "asio::any_completion_executor::any_completion_executor")
    set(ok TRUE)
  elseif(field STREQUAL "asio::any_completion_executor::any_completion_executor()")
    set(entity "asio::any_completion_executor::any_completion_executor")
    set(ok TRUE)
  elseif(field STREQUAL "asio::detail::thread_context::top_of_thread_call_stack()")
    set(entity "asio::detail::thread_context::top_of_thread_call_stack")
    set(ok TRUE)
  elseif(field STREQUAL "asio::config_service::shutdown()")
    set(entity "asio::config_service::shutdown")
    set(ok TRUE)
  endif()
  set(${out_entity} "${entity}" PARENT_SCOPE)
  set(${out_ok} ${ok} PARENT_SCOPE)
endfunction()

# FX01-R5A: extracts the MSVC diagnostic code and target field in one pass.
# The code is captured once from the diagnostic head (`<object or LINK> :
# [fatal] error/错误 LNKxxxx:`) at the start of the line (optional build
# sequence number, whitespace and drive letter allowed); it is never searched
# in the referrer, project suffix or elsewhere in the line. Both outputs are
# empty when the head does not match.
function(fx01_msvc_target line out_code out_field)
  set(code "")
  set(field "")
  if(line MATCHES "^[ \t]*([0-9]+>[ \t]*)?(.*)[ \t]+:[ \t]*(fatal[ \t]+)?(error|错误)[ \t]+(LNK[0-9][0-9][0-9][0-9]):[ \t]*(.*)$")
    set(code "${CMAKE_MATCH_5}")
    set(rest "${CMAKE_MATCH_6}")
    # Unresolved-symbol diagnostics may carry a known English or Chinese
    # prefix before the target field; strip only that prefix.
    if(rest MATCHES "^unresolved external symbol[ \t]+(.*)$")
      set(rest "${CMAKE_MATCH_1}")
    elseif(rest MATCHES "^无法解析的外部符号[ \t]*(.*)$")
      set(rest "${CMAKE_MATCH_1}")
    endif()
    string(STRIP "${rest}" rest)
    if(rest MATCHES "^\"([^\"]+)\"")
      set(field "${CMAKE_MATCH_1}")
    elseif(rest MATCHES "^([^ \t\"]+)")
      set(field "${CMAKE_MATCH_1}")
    endif()
  endif()
  set(${out_code} "${code}" PARENT_SCOPE)
  set(${out_field} "${field}" PARENT_SCOPE)
endfunction()

# Extract the diagnosed target field from linker output.
#   kind = "missing"   -> MSVC LNK2001/LNK2019 unresolved field;
#                         GNU/Clang "undefined reference to `sym'";
#                         lld "undefined symbol: <field>".
#   kind = "duplicate" -> MSVC LNK2005 duplicate field;
#                         GNU/Clang "multiple definition of `sym'";
#                         lld "duplicate symbol: <field>".
# The field is returned only when the complete target matches the verified
# mapping above; otherwise the line is skipped. Returns out_symbol/out_line
# empty when nothing matches. Never accepts summary-only lines (LNK1120 /
# "ld returned"), paths or referrers. Lines are split on newlines only; a
# literal ';' is preserved. GNU/lld diagnostics are parsed at their own entry
# points first, so a path containing "LNK" never switches them to MSVC.
function(fx01_match_link kind text out_symbol out_line)
  set(found_symbol "")
  set(found_line "")
  string(REPLACE "\r\n" "\n" norm "${text}")
  string(REPLACE ";" "__FX01_SEMI__" norm "${norm}")
  string(REPLACE "\n" ";" lines "${norm}")
  foreach(line_raw IN LISTS lines)
    if(NOT found_symbol STREQUAL "")
      continue()
    endif()
    string(REPLACE "__FX01_SEMI__" ";" line "${line_raw}")
    set(cand "")
    if(kind STREQUAL "missing")
      if(line MATCHES "undefined reference to [`'\"]([^`'\"]+)[`'\"]")
        set(cand "${CMAKE_MATCH_1}")
      elseif(line MATCHES "undefined symbol:[ \t]*(.+)$")
        set(cand "${CMAKE_MATCH_1}")
      else()
        fx01_msvc_target("${line}" msvc_code cand)
        if(NOT msvc_code STREQUAL "LNK2001" AND NOT msvc_code STREQUAL "LNK2019")
          set(cand "")
        endif()
      endif()
    elseif(kind STREQUAL "duplicate")
      if(line MATCHES "multiple definition of [`'\"]([^`'\"]+)[`'\"]")
        set(cand "${CMAKE_MATCH_1}")
      elseif(line MATCHES "duplicate symbol:[ \t]*(.+)$")
        set(cand "${CMAKE_MATCH_1}")
      else()
        fx01_msvc_target("${line}" msvc_code cand)
        if(NOT msvc_code STREQUAL "LNK2005")
          set(cand "")
        endif()
      endif()
    endif()
    if(NOT cand STREQUAL "")
      string(STRIP "${cand}" cand)
      # Strip one pair of matching surrounding quotes from lld-style fields.
      if(cand MATCHES "^\"(.*)\"$" OR cand MATCHES "^'(.*)'$" OR cand MATCHES "^`(.*)'$")
        set(cand "${CMAKE_MATCH_1}")
      endif()
      fx01_known_entity("${cand}" entity ok)
      if(ok)
        set(found_symbol "${cand}")
        set(found_line "${line}")
      endif()
    endif()
  endforeach()
  set(${out_symbol} "${found_symbol}" PARENT_SCOPE)
  set(${out_line} "${found_line}" PARENT_SCOPE)
endfunction()

# Fixed-string self-check shared by both X04 tests (no extra CTest names).
# Every sample is passed as one quoted argument; each (kind,id) is counted
# once and prints the full input, matched line/symbol, expected and verdict.
# Positive samples also compare the matched entity, not just non-emptiness.
# Any mismatch is a FATAL_ERROR.
function(fx01_self_check)
  set(pass 0)
  set(total 0)

  # ---- MSVC samples ----
  set(m_app_param "main.obj : error LNK2019: unresolved external symbol \"void __cdecl app::send(class asio::io_context &)\" (?send@app@@YAXAEAVio_context@asio@@@Z) referenced in function \"int __cdecl app::run(void)\" (?run@app@@YAHXZ) [E:\\\\Code\\\\mmsg_on_asio\\\\build\\\\x.vcxproj]")
  set(m_app_return "main.obj : error LNK2019: unresolved external symbol \"class asio::error_category const & __cdecl app::category(void)\" (?category@app@@YAAEBVerror_category@std@@XZ) referenced in function \"int __cdecl app::run(void)\" (?run@app@@YAHXZ)")
  set(m_wsacleanup "main.obj : error LNK2019: unresolved external symbol __imp_WSACleanup referenced in function \"void __cdecl asio::detail::cleanup(void)\" (?cleanup@detail@asio@@YAXXZ)")
  set(m_wsacleanup_localized "main.obj : error LNK2019: 无法解析的外部符号 __imp_WSACleanup，函数 \"void __cdecl asio::detail::cleanup(void)\" (?cleanup@detail@asio@@YAXXZ) 中引用了该符号")
  set(m_path_only "E:\\\\work\\\\mmsg\\\\build\\\\foo.obj : error LNK2019: unresolved external symbol __imp_foo referenced in function \"void __cdecl asio::detail::cleanup(void)\" (?cleanup@detail@asio@@YAXXZ)")
  set(m_summary "LINK : fatal error LNK1120: 1 unresolved externals")
  set(m_syntax "main.cpp(10): error C2143: syntax error: missing ';' before '}'")
  set(m_non_asio_dup "a.obj : error LNK2005: \"int __cdecl foo(void)\" (?foo@@YAHXZ) already defined in b.obj")
  set(m_app_dup "a.obj : error LNK2005: \"void __cdecl app::send(class asio::io_context &)\" (?send@app@@YAXAEAVio_context@asio@@@Z) already defined in b.obj")
  set(m_missing_real "main.obj : error LNK2019: unresolved external symbol \"class std::error_category const & __cdecl asio::system_category(void)\" (?system_category@asio@@YAAEBVerror_category@std@@XZ) referenced in function \"class std::error_category const & __cdecl asio::error::get_system_category(void)\" (?get_system_category@error@asio@@YAAEBVerror_category@std@@XZ) [E:\\\\Code\\\\mmsg_on_asio\\\\build\\\\x.vcxproj]")
  set(m_dup_real "duplicate_src.obj : error LNK2005: \"bool __cdecl asio::ip::operator==(class asio::ip::address const &,class asio::ip::address const &)\" (??8ip@asio@@YA_NAEBVaddress@01@0@Z) already defined in src.obj [E:\\\\Code\\\\mmsg_on_asio\\\\build\\\\x.vcxproj]")
  set(m_mixed "a.obj : error LNK2019: unresolved external symbol \"void __cdecl app::send(class asio::io_context &)\" (?send@app@@YAXAEAVio_context@asio@@@Z) referenced in function \"int __cdecl app::run(void)\"\nmain.obj : error LNK2019: unresolved external symbol \"class std::error_category const & __cdecl asio::system_category(void)\" (?system_category@asio@@YAAEBVerror_category@std@@XZ) referenced in function \"void __cdecl asio::error::get_system_category(void)\"")

  # ---- GNU/Clang samples ----
  set(g_app_param "main.cpp:(.text+0x10): undefined reference to \\`app::send(asio::io_context&)'")
  set(g_app_return "main.cpp:(.text+0x10): undefined reference to \\`app::category()'")
  set(g_wsacleanup "main.cpp:(.text+0x10): undefined reference to \\`__imp_WSACleanup'")
  set(g_path_only "/home/mmsg/build/foo.o: in function \\`bar': foo.cpp:(.text+0x1): undefined reference to \\`baz'")
  set(g_summary "collect2: error: ld returned 1 exit status")
  set(g_syntax "main.cpp:10:5: error: expected ';' before '}' token")
  set(g_non_asio_dup "b.o:(.bss+0x0): multiple definition of \\`foo'")
  set(g_app_dup "b.o:(.text+0x10): multiple definition of \\`app::send(asio::io_context&)'")
  set(g_missing_real "main.cpp:(.text+0x10): undefined reference to \\`asio::error::get_netdb_category()'")
  set(g_dup_real "duplicate_src.o:(.text+0x20): multiple definition of \\`asio::any_completion_executor::any_completion_executor(asio::any_completion_executor&&)'")
  set(g_mixed "main.cpp:(.text+0x10): undefined reference to \\`app::send(asio::io_context&)'\nmain.cpp:(.text+0x20): undefined reference to \\`asio::error::get_netdb_category()'")

  # FX01-R4A: independent expected lines for the mixed multi-line samples.
  set(m_mixed_l2 "main.obj : error LNK2019: unresolved external symbol \"class std::error_category const & __cdecl asio::system_category(void)\" (?system_category@asio@@YAAEBVerror_category@std@@XZ) referenced in function \"void __cdecl asio::error::get_system_category(void)\"")
  set(g_mixed_l2 "main.cpp:(.text+0x20): undefined reference to \\`asio::error::get_netdb_category()'")

  # Reject samples (both outputs empty); positives and mixed samples compare
  # the actual symbol, its entity and the matched line against independent
  # expectations. Any mismatch is a FATAL_ERROR.
  macro(fx01_expect kind id expect_entity expect_symbol expect_line sample_text)
    math(EXPR total "${total} + 1")
    fx01_match_link("${kind}" "${sample_text}" fx01_sym fx01_line)
    set(fx01_entity "")
    set(fx01_got 0)
    if(NOT fx01_sym STREQUAL "")
      fx01_known_entity("${fx01_sym}" fx01_entity fx01_known)
      if(fx01_known)
        set(fx01_got 1)
      endif()
    endif()
    set(fx01_expect_flag 0)
    if(NOT "${expect_entity}" STREQUAL "")
      set(fx01_expect_flag 1)
    endif()
    set(fx01_ok 0)
    if(fx01_got EQUAL fx01_expect_flag)
      if(fx01_expect_flag EQUAL 0)
        if(fx01_sym STREQUAL "" AND fx01_line STREQUAL "")
          set(fx01_ok 1)
        endif()
      elseif(fx01_entity STREQUAL "${expect_entity}" AND
          fx01_sym STREQUAL "${expect_symbol}" AND
          fx01_line STREQUAL "${expect_line}")
        set(fx01_ok 1)
      endif()
    endif()
    if(fx01_ok)
      math(EXPR pass "${pass} + 1")
      message(STATUS "FX01 selfcheck [${kind}:${id}] expected_entity='${expect_entity}' expected_symbol='${expect_symbol}' expected_line='${expect_line}' actual_symbol='${fx01_sym}' entity='${fx01_entity}' line='${fx01_line}' input='${sample_text}' result=match")
    else()
      message(FATAL_ERROR "FX01 selfcheck [${kind}:${id}] expected_entity='${expect_entity}' expected_symbol='${expect_symbol}' expected_line='${expect_line}' actual_symbol='${fx01_sym}' entity='${fx01_entity}' line='${fx01_line}' input='${sample_text}' result=MISMATCH")
    endif()
  endmacro()

  # Reject samples: both kinds must reject them (wrong kind or non-library entity).
  foreach(sample_id IN ITEMS
      m_app_param m_app_return m_wsacleanup m_wsacleanup_localized m_path_only
      m_summary m_syntax m_non_asio_dup m_app_dup
      g_app_param g_app_return g_wsacleanup g_path_only g_summary g_syntax
      g_non_asio_dup g_app_dup)
    fx01_expect("missing" "${sample_id}" "" "" "" "${${sample_id}}")
    fx01_expect("duplicate" "${sample_id}" "" "" "" "${${sample_id}}")
  endforeach()

  # Missing/duplicate swapped: real duplicate input under missing kind (and
  # vice versa) must be rejected.
  fx01_expect("missing" "swap-msvc-dup" "" "" "" "${m_dup_real}")
  fx01_expect("duplicate" "swap-msvc-missing" "" "" "" "${m_missing_real}")
  fx01_expect("missing" "swap-gnu-dup" "" "" "" "${g_dup_real}")
  fx01_expect("duplicate" "swap-gnu-missing" "" "" "" "${g_missing_real}")

  # Accept samples: the matched entity must equal the expected one.
  fx01_expect("missing" "real-msvc-missing" "asio::system_category" "class std::error_category const & __cdecl asio::system_category(void)" "${m_missing_real}" "${m_missing_real}")
  fx01_expect("duplicate" "real-msvc-dup" "asio::ip::operator==" "bool __cdecl asio::ip::operator==(class asio::ip::address const &,class asio::ip::address const &)" "${m_dup_real}" "${m_dup_real}")
  fx01_expect("missing" "real-gnu-missing" "asio::error::get_netdb_category" "asio::error::get_netdb_category()" "${g_missing_real}" "${g_missing_real}")
  fx01_expect("duplicate" "real-gnu-dup" "asio::any_completion_executor::any_completion_executor" "asio::any_completion_executor::any_completion_executor(asio::any_completion_executor&&)" "${g_dup_real}" "${g_dup_real}")

  # Mixed multi-line output: only the line with the library entity is reported.
  fx01_expect("missing" "mixed-msvc" "asio::system_category" "class std::error_category const & __cdecl asio::system_category(void)" "${m_mixed_l2}" "${m_mixed}")
  fx01_expect("missing" "mixed-gnu" "asio::error::get_netdb_category" "asio::error::get_netdb_category()" "${g_mixed_l2}" "${g_mixed}")

  # FX01-R4A: template / return-type / multi-char / parameter-only samples.
  set(g_template_missing "main.cpp:(.text+0x10): undefined reference to \\`void app::send<int, asio::io_context>()'")
  set(g_template_dup "b.o:(.text+0x10): multiple definition of \\`void app::send<int, asio::io_context>()'")
  set(m_template_missing "main.obj : error LNK2019: unresolved external symbol \"void __cdecl app::send<int, class asio::io_context>(void)\" (?send@?$send@app@@YAXH@Z) referenced in function \"int __cdecl app::run(void)\" (?run@app@@YAHXZ)")
  set(m_template_dup "a.obj : error LNK2005: \"void __cdecl app::send<int, class asio::io_context>(void)\" (?send@?$send@app@@YAXH@Z) already defined in b.obj")
  set(lld_return_missing "ld.lld: error: undefined symbol: asio::io_context& app::context()")
  set(lld_return_dup "ld.lld: error: duplicate symbol: asio::io_context& app::context()")
  set(lld_real_missing "ld.lld: error: undefined symbol: asio::error::get_netdb_category()")
  set(lld_real_dup "ld.lld: error: duplicate symbol: asio::any_completion_executor::any_completion_executor(asio::any_completion_executor&&)")
  set(g_name_before "main.cpp:(.text+0x10): undefined reference to \\`my_asio::send()'")
  set(g_name_after "main.cpp:(.text+0x10): undefined reference to \\`asio_extra::send()'")
  set(m_name_before "main.obj : error LNK2019: unresolved external symbol \"void __cdecl my_asio::send(void)\" (?send@my_asio@@YAXXZ) referenced in function \"int __cdecl app::run(void)\"")
  set(m_name_after "main.obj : error LNK2019: unresolved external symbol \"void __cdecl asio_extra::send(void)\" (?send@asio_extra@@YAXXZ) referenced in function \"int __cdecl app::run(void)\"")
  set(lld_param_only "ld.lld: error: undefined symbol: void app::send(asio::io_context&)")
  set(g_referrer_asio "/home/mmsg/build/foo.o: in function \\`app::send(asio::io_context&)': foo.cpp:(.text+0x1): undefined reference to \\`baz'")
  fx01_expect("missing" "g-template-missing" "" "" "" "${g_template_missing}")
  fx01_expect("duplicate" "g-template-dup" "" "" "" "${g_template_dup}")
  fx01_expect("missing" "m-template-missing" "" "" "" "${m_template_missing}")
  fx01_expect("duplicate" "m-template-dup" "" "" "" "${m_template_dup}")
  fx01_expect("missing" "lld-return-missing" "" "" "" "${lld_return_missing}")
  fx01_expect("duplicate" "lld-return-dup" "" "" "" "${lld_return_dup}")
  fx01_expect("missing" "mixed-g-template-missing" "asio::error::get_netdb_category" "asio::error::get_netdb_category()" "${g_missing_real}" "${g_template_missing}\n${g_missing_real}")
  fx01_expect("duplicate" "mixed-g-template-dup" "asio::any_completion_executor::any_completion_executor" "asio::any_completion_executor::any_completion_executor(asio::any_completion_executor&&)" "${g_dup_real}" "${g_template_dup}\n${g_dup_real}")
  fx01_expect("missing" "mixed-m-template-missing" "asio::system_category" "class std::error_category const & __cdecl asio::system_category(void)" "${m_missing_real}" "${m_template_missing}\n${m_missing_real}")
  fx01_expect("duplicate" "mixed-m-template-dup" "asio::ip::operator==" "bool __cdecl asio::ip::operator==(class asio::ip::address const &,class asio::ip::address const &)" "${m_dup_real}" "${m_template_dup}\n${m_dup_real}")
  fx01_expect("missing" "mixed-lld-return-missing" "asio::error::get_netdb_category" "asio::error::get_netdb_category()" "${lld_real_missing}" "${lld_return_missing}\n${lld_real_missing}")
  fx01_expect("duplicate" "mixed-lld-return-dup" "asio::any_completion_executor::any_completion_executor" "asio::any_completion_executor::any_completion_executor(asio::any_completion_executor&&)" "${lld_real_dup}" "${lld_return_dup}\n${lld_real_dup}")
  fx01_expect("missing" "lld-real-missing" "asio::error::get_netdb_category" "asio::error::get_netdb_category()" "${lld_real_missing}" "${lld_real_missing}")
  fx01_expect("duplicate" "lld-real-dup" "asio::any_completion_executor::any_completion_executor" "asio::any_completion_executor::any_completion_executor(asio::any_completion_executor&&)" "${lld_real_dup}" "${lld_real_dup}")
  foreach(sample_id IN ITEMS g_name_before g_name_after m_name_before m_name_after lld_param_only g_referrer_asio)
    fx01_expect("missing" "${sample_id}" "" "" "" "${${sample_id}}")
    fx01_expect("duplicate" "${sample_id}" "" "" "" "${${sample_id}}")
  endforeach()
  # FX01-R5A: diagnostic code and target field come from the same head; path
  # text containing LNKxxxx must not select the kind, and the Chinese
  # unresolved-symbol prefix must be stripped. Chinese samples are synthetic
  # self-check inputs (not a claim that the real toolchain was switched).
  set(m_path_2019_on_2005 "duplicate_src.obj : error LNK2005: \"unsigned long __cdecl asio::detail::win_tss_ptr_create(void)\" (?win_tss_ptr_create@detail@asio@@YAKXZ) already defined in src.obj [E:\\\\LNK2019\\\\x.vcxproj]")
  set(m_path_2005_on_2019 "main.obj : error LNK2019: unresolved external symbol \"class std::error_category const & __cdecl asio::system_category(void)\" (?system_category@asio@@YAAEBVerror_category@std@@XZ) referenced in function \"class std::error_category const & __cdecl asio::error::get_system_category(void)\" (?get_system_category@error@asio@@YAAEBVerror_category@std@@XZ) [E:\\\\LNK2005\\\\x.vcxproj]")
  set(m_path_2019_on_2099 "main.obj : error LNK2099: unresolved external symbol \"class std::error_category const & __cdecl asio::system_category(void)\" (?system_category@asio@@YAAEBVerror_category@std@@XZ) referenced in function \"int __cdecl app::run(void)\" [E:\\\\LNK2019\\\\x.vcxproj]")
  set(m_path_only_no_code "LNK2019.obj : error C2143: syntax error: missing ';' before '}'")
  set(m_zh_system_referrer "main.obj : error LNK2019: 无法解析的外部符号 __imp_WSACleanup，函数 \"class std::error_category const & __cdecl asio::system_category(void)\" (?system_category@asio@@YAAEBVerror_category@std@@XZ) 中引用了该符号")
  set(m_zh_2019 "main.obj : error LNK2019: 无法解析的外部符号 \"class std::error_category const & __cdecl asio::system_category(void)\" (?system_category@asio@@YAAEBVerror_category@std@@XZ) 中引用了该符号")
  set(m_zh_2001 "mmsg_instantiations.obj : error LNK2001: 无法解析的外部符号 \"class std::error_category const & __cdecl asio::system_category(void)\" (?system_category@asio@@YAAEBVerror_category@std@@XZ)")
  set(m_zh_2005 "duplicate_src.obj : error LNK2005: \"unsigned long __cdecl asio::detail::win_tss_ptr_create(void)\" (?win_tss_ptr_create@detail@asio@@YAKXZ) 已经在 src.obj 中定义")
  fx01_expect("missing" "path-2019-on-2005" "" "" "" "${m_path_2019_on_2005}")
  fx01_expect("duplicate" "path-2005-on-2019" "" "" "" "${m_path_2005_on_2019}")
  fx01_expect("missing" "path-2019-on-2099" "" "" "" "${m_path_2019_on_2099}")
  fx01_expect("missing" "path-only-no-code" "" "" "" "${m_path_only_no_code}")
  fx01_expect("missing" "zh-system-referrer" "" "" "" "${m_zh_system_referrer}")
  fx01_expect("missing" "zh-2019" "asio::system_category" "class std::error_category const & __cdecl asio::system_category(void)" "${m_zh_2019}" "${m_zh_2019}")
  fx01_expect("missing" "zh-2001" "asio::system_category" "class std::error_category const & __cdecl asio::system_category(void)" "${m_zh_2001}" "${m_zh_2001}")
  fx01_expect("duplicate" "zh-2005" "asio::detail::win_tss_ptr_create" "unsigned long __cdecl asio::detail::win_tss_ptr_create(void)" "${m_zh_2005}" "${m_zh_2005}")
  fx01_expect("missing" "mixed-wrong-code" "asio::system_category" "class std::error_category const & __cdecl asio::system_category(void)" "${m_missing_real}" "${m_path_2019_on_2005}\n${m_missing_real}")
  fx01_expect("duplicate" "mixed-wrong-code" "asio::ip::operator==" "bool __cdecl asio::ip::operator==(class asio::ip::address const &,class asio::ip::address const &)" "${m_dup_real}" "${m_path_2005_on_2019}\n${m_dup_real}")

  message(STATUS "FX01 selfcheck summary: ${pass}/${total} matched")
endfunction()
# Subproject configure uses the parent's generator, platform/toolset/instance,
# compiler and configuration. Single-config generators pass the same absolute
# C++ compiler and CMAKE_BUILD_TYPE; multi-config pass the same generator
# instance and -A/-T. Toolchain file is forwarded when present (Android).
function(fx01_run_configure source_dir build_dir)
  set(cmd_args
    -S "${source_dir}" -B "${build_dir}"
    "-DMMSG_INCLUDE_DIR=${MMSG_INCLUDE_DIR}"
    "-DASIO_INCLUDE_DIR=${ASIO_INCLUDE_DIR}"
    "-DCONSUMER_DIR=${CONSUMER_DIR}"
    "-DTESTS_DIR=${TESTS_DIR}"
    "-DMMSG_FAIL_KIND=${MMSG_FAIL_KIND}"
    -G "${GENERATOR}")
  # B02 only: the backend-disabled sub-build selects its macro through
  # MMSG_FAIL_DEFINE (the other three sub-builds use MMSG_FAIL_KIND).
  if("${MMSG_FAIL_KIND}" STREQUAL "" AND NOT "${FAIL_DEFINE}" STREQUAL "")
    list(APPEND cmd_args "-DMMSG_FAIL_DEFINE=${FAIL_DEFINE}")
  endif()
  if(NOT "${GENERATOR_PLATFORM}" STREQUAL "")
    list(APPEND cmd_args -A "${GENERATOR_PLATFORM}")
  endif()
  if(NOT "${GENERATOR_TOOLSET}" STREQUAL "")
    list(APPEND cmd_args -T "${GENERATOR_TOOLSET}")
  endif()
  if(NOT "${GENERATOR_INSTANCE}" STREQUAL "")
    list(APPEND cmd_args "-DCMAKE_GENERATOR_INSTANCE=${GENERATOR_INSTANCE}")
  endif()
  if(NOT "${TOOLCHAIN_FILE}" STREQUAL "")
    list(APPEND cmd_args "-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN_FILE}")
  endif()
  if(IS_MULTI_CONFIG)
    # Multi-config (VS): configuration is chosen at build/test time; the
    # compiler is selected by the generator instance/toolset above.
  else()
    list(APPEND cmd_args "-DCMAKE_BUILD_TYPE=${CONFIG}")
    if(NOT "${CXX_COMPILER}" STREQUAL "")
      list(APPEND cmd_args "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}")
    endif()
  endif()
  string(REPLACE ";" " " cmd_text "${CMAKE_COMMAND};${cmd_args}")
  execute_process(COMMAND "${CMAKE_COMMAND}" ${cmd_args}
    RESULT_VARIABLE configure_result OUTPUT_VARIABLE configure_out
    ERROR_VARIABLE configure_err)
  fx01_write_stage_log("${build_dir}/configure.log" "${cmd_text}"
    "${configure_result}" "${configure_out}\n${configure_err}")
  if(NOT configure_result EQUAL 0)
    message(FATAL_ERROR "configure failed unexpectedly (config=${CONFIG}, target=${FX01_TARGET}, command: ${cmd_text}):\n${configure_out}\n${configure_err}")
  endif()
  # Verify the child compiler/config matches the parent. For multi-config
  # generators the compiler is recorded in CMakeCXXCompiler.cmake, not the
  # cache; single-config generators record it in CMakeCache.txt.
  file(READ "${build_dir}/CMakeCache.txt" cache_txt)
  file(GLOB compiler_files "${build_dir}/CMakeFiles/*/CMakeCXXCompiler.cmake")
  list(LENGTH compiler_files compiler_file_count)
  if(compiler_file_count GREATER 0)
    list(GET compiler_files 0 compiler_file)
  endif()
  if(IS_MULTI_CONFIG)
    if(NOT compiler_file_count GREATER 0)
      message(FATAL_ERROR "compiler info file missing under ${build_dir}/CMakeFiles/*/CMakeCXXCompiler.cmake")
    endif()
    file(READ "${compiler_file}" compiler_txt)
    if(NOT compiler_txt MATCHES "set\\(CMAKE_CXX_COMPILER \"([^\"]+)\"\\)")
      message(FATAL_ERROR "compiler info file has no CMAKE_CXX_COMPILER: ${compiler_file}")
    endif()
    set(child_compiler "${CMAKE_MATCH_1}")
  else()
    if(NOT cache_txt MATCHES "CMAKE_CXX_COMPILER:[A-Z]+=([^\r\n]+)")
      message(FATAL_ERROR "child CMakeCache.txt has no CMAKE_CXX_COMPILER")
    endif()
    set(child_compiler "${CMAKE_MATCH_1}")
  endif()
  get_filename_component(child_compiler "${child_compiler}" ABSOLUTE)
  get_filename_component(parent_compiler "${CXX_COMPILER}" ABSOLUTE)
  file(TO_CMAKE_PATH "${child_compiler}" child_compiler_n)
  file(TO_CMAKE_PATH "${parent_compiler}" parent_compiler_n)
  if(WIN32)
    string(TOLOWER "${child_compiler_n}" child_compiler_n)
    string(TOLOWER "${parent_compiler_n}" parent_compiler_n)
  endif()
  if(NOT child_compiler_n STREQUAL parent_compiler_n)
    message(FATAL_ERROR "child compiler ${child_compiler} != parent compiler ${parent_compiler}")
  endif()
  if(IS_MULTI_CONFIG)
    if(NOT cache_txt MATCHES "CMAKE_GENERATOR:INTERNAL=([^\r\n]+)")
      message(FATAL_ERROR "child CMakeCache.txt has no CMAKE_GENERATOR")
    endif()
    if(NOT CMAKE_MATCH_1 STREQUAL GENERATOR)
      message(FATAL_ERROR "child generator ${CMAKE_MATCH_1} != parent ${GENERATOR}")
    endif()
  else()
    if(NOT cache_txt MATCHES "CMAKE_BUILD_TYPE:STRING=([^\r\n]+)")
      message(FATAL_ERROR "child CMakeCache.txt has no CMAKE_BUILD_TYPE")
    endif()
    if(NOT CMAKE_MATCH_1 STREQUAL CONFIG)
      message(FATAL_ERROR "child build type ${CMAKE_MATCH_1} != parent ${CONFIG}")
    endif()
  endif()
  # Compiler id/version from the generated compiler info file.
  if(compiler_file_count GREATER 0 AND EXISTS "${compiler_file}")
    file(READ "${compiler_file}" compiler_txt)
    if(compiler_txt MATCHES "set\\(CMAKE_CXX_COMPILER_ID \"([^\"]+)\"\\)")
      if(NOT CMAKE_MATCH_1 STREQUAL CXX_COMPILER_ID)
        message(FATAL_ERROR "child compiler id ${CMAKE_MATCH_1} != parent ${CXX_COMPILER_ID}")
      endif()
    endif()
    if(compiler_txt MATCHES "set\\(CMAKE_CXX_COMPILER_VERSION \"([^\"]+)\"\\)")
      if(NOT CMAKE_MATCH_1 STREQUAL CXX_COMPILER_VERSION)
        message(FATAL_ERROR "child compiler version ${CMAKE_MATCH_1} != parent ${CXX_COMPILER_VERSION}")
      endif()
    endif()
  else()
    message(FATAL_ERROR "compiler info file missing under ${build_dir}/CMakeFiles/*/CMakeCXXCompiler.cmake")
  endif()
  message(STATUS "FX01 child configure OK: compiler=${child_compiler} id=${CXX_COMPILER_ID} version=${CXX_COMPILER_VERSION} config=${CONFIG} generator=${GENERATOR}")
endfunction()

function(fx01_build build_dir target out_var log_name)
  set(cmd_args --build "${build_dir}" --config "${CONFIG}" --target "${target}")
  string(REPLACE ";" " " cmd_text "${CMAKE_COMMAND};${cmd_args}")
  # cmake --build emits UTF-8. Keep localized linker diagnostics intact
  # when execute_process would otherwise decode them with the console code page.
  execute_process(COMMAND "${CMAKE_COMMAND}" ${cmd_args}
    ENCODING UTF-8
    RESULT_VARIABLE build_result OUTPUT_VARIABLE build_out ERROR_VARIABLE build_err)
  set(log_text "${build_out}\n${build_err}")
  fx01_write_stage_log("${build_dir}/${log_name}" "${cmd_text}" "${build_result}" "${log_text}")
  set(${out_var} "${build_result}" PARENT_SCOPE)
  set(${out_var}_OUT "${log_text}" PARENT_SCOPE)
endfunction()
