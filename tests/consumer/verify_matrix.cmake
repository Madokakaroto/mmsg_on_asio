# FX02: reproducible consumer isolation matrix.
#
# Usage (from the repository root; all -D arguments must precede -P):
#   cmake -DBASE_DIR=<new empty dir> -DGENERATOR="Visual Studio 17 2022" \
#         -DGENERATOR_PLATFORM=x64 -DCONFIG=Release \
#         -P tests/consumer/verify_matrix.cmake
#   cmake -DBASE_DIR=<new empty dir> -DGENERATOR=Ninja -DCONFIG=Release \
#         -P tests/consumer/verify_matrix.cmake
#
# Configures/builds four independent consumer directories:
#   default-on, default-off, explicit-on, explicit-off
# -on  -> -DBUILD_TESTING=ON  (runs all three consumer CTests)
# -off -> -DBUILD_TESTING=OFF (0 tests; targets still build, not run)
# explicit-* passes -DMMSG_ASIO_INCLUDE_DIR=<same absolute Asio include path>.
# CONFIG selects the configuration actually configured/built/tested (Debug by
# default); the directory names do not imply Debug or Release.
#
# Every target is validated by one target-level function
# (fx02_validate_target): all C++ compile groups must use C++20 or higher and
# define ASIO_STANDALONE; ASIO_SEPARATE_COMPILATION is parsed by name with
# Asio's defined() semantics (NAME=VALUE counts as defined) and must match the
# target mode; sources are cross-checked between sources[i].compileGroupIndex
# and compileGroups[g].sourceIndexes; main.cpp, mmsg_instantiations.cpp,
# composed_instantiations.cpp and (separate only) the specified
# tests/consumer/src.cpp must be present on normalized absolute paths and
# covered by a validated compile group; implementation TU counts are 0/0,
# 0/0, 1/1 for consumer, consumer_header_only, consumer_separate.

cmake_minimum_required(VERSION 3.21)

if(NOT DEFINED GENERATOR OR "${GENERATOR}" STREQUAL "")
  message(FATAL_ERROR "GENERATOR must be set (pass -D before -P)")
endif()
if(NOT DEFINED BASE_DIR OR "${BASE_DIR}" STREQUAL "")
  message(FATAL_ERROR "BASE_DIR must be set to a new empty directory (pass -D before -P)")
endif()
if(NOT DEFINED GENERATOR_PLATFORM)
  set(GENERATOR_PLATFORM "")
endif()
if(NOT DEFINED CONFIG OR "${CONFIG}" STREQUAL "")
  set(CONFIG "Debug")
endif()

get_filename_component(CONSUMER_DIR "${CMAKE_CURRENT_LIST_DIR}" ABSOLUTE)
get_filename_component(ROOT_DIR "${CONSUMER_DIR}/../.." ABSOLUTE)
set(ASIO_INCLUDE_DIR_RAW "${ROOT_DIR}/third_party/asio/include")
if(NOT EXISTS "${ASIO_INCLUDE_DIR_RAW}/asio/version.hpp")
  message(FATAL_ERROR "Asio not found at ${ASIO_INCLUDE_DIR_RAW}")
endif()
file(REAL_PATH "${ASIO_INCLUDE_DIR_RAW}" ASIO_INCLUDE_DIR)
file(READ "${ASIO_INCLUDE_DIR}/asio/version.hpp" asio_version_hpp)
if(NOT asio_version_hpp MATCHES "#define ASIO_VERSION ([0-9]+)")
  message(FATAL_ERROR "cannot read ASIO_VERSION from ${ASIO_INCLUDE_DIR}")
endif()
set(ASIO_VERSION "${CMAKE_MATCH_1}")
file(SHA256 "${ASIO_INCLUDE_DIR}/asio/version.hpp" ASIO_VERSION_SHA256)
message(STATUS "FX02 root=${ROOT_DIR}")
message(STATUS "FX02 asio_include=${ASIO_INCLUDE_DIR} ASIO_VERSION=${ASIO_VERSION} version.hpp_sha256=${ASIO_VERSION_SHA256}")
message(STATUS "FX02 config=${CONFIG} generator=${GENERATOR} platform=${GENERATOR_PLATFORM}")

if(NOT DEFINED IS_MULTI_CONFIG)
  set(IS_MULTI_CONFIG FALSE)
  if(GENERATOR MATCHES "Visual Studio|Xcode|Multi-Config")
    set(IS_MULTI_CONFIG TRUE)
  endif()
endif()

set(IMPL_SOURCE "${CONSUMER_DIR}/src.cpp")
file(TO_CMAKE_PATH "${IMPL_SOURCE}" IMPL_SOURCE_CMAKE)
get_filename_component(IMPL_SOURCE_NORM "${IMPL_SOURCE_CMAKE}" ABSOLUTE)
file(TO_CMAKE_PATH "${ROOT_DIR}" ROOT_DIR_CMAKE)
get_filename_component(ROOT_DIR_NORM "${ROOT_DIR_CMAKE}" ABSOLUTE)

# ---- validator helpers (self-checked before any real directory runs) ----

# True when a C++ standard flag fragment means C++20 or higher.
function(fx02_std_ok frag_text out_var)
  if(frag_text MATCHES "[/-]std[:=](gnu\\+\\+|c\\+\\+)(20|23|26|2a|2b|2c)|[/-]std[:=](c\\+\\+latest)")
    set(${out_var} TRUE PARENT_SCOPE)
  else()
    set(${out_var} FALSE PARENT_SCOPE)
  endif()
endfunction()

# Parses a define entry ("NAME" or "NAME=VALUE") into its macro name.
function(fx02_define_name entry out_name)
  set(name "${entry}")
  string(FIND "${name}" "=" eq)
  if(NOT eq EQUAL -1)
    string(SUBSTRING "${name}" 0 ${eq} name)
  endif()
  string(STRIP "${name}" name)
  set(${out_name} "${name}" PARENT_SCOPE)
endfunction()

# True when the define list contains macro `want` (any value, including =0,
# matching Asio's defined() semantics).
function(fx02_has_define def_list want out_var)
  set(found FALSE)
  foreach(entry IN LISTS def_list)
    fx02_define_name("${entry}" name)
    if(name STREQUAL want)
      set(found TRUE)
    endif()
  endforeach()
  set(${out_var} ${found} PARENT_SCOPE)
endfunction()

# Normalizes one source path against the source root (absolute stays absolute;
# relative is joined to source_root), then collapses "." and ".." segments.
function(fx02_normalize_path raw source_root out_abs)
  file(TO_CMAKE_PATH "${raw}" p)
  if(IS_ABSOLUTE "${p}")
    get_filename_component(abs "${p}" ABSOLUTE)
  else()
    get_filename_component(abs "${source_root}/${p}" ABSOLUTE)
  endif()
  set(${out_abs} "${abs}" PARENT_SCOPE)
endfunction()

# Validates one compile group's flags/defines against the target mode.
function(fx02_group_ok target_name group_index frag_text def_list msg_var)
  set(err "")
  fx02_std_ok("${frag_text}" std_ok)
  if(NOT std_ok)
    set(err "group ${group_index} lacks C++20 or higher: '${frag_text}'")
  endif()
  if(err STREQUAL "")
    fx02_has_define("${def_list}" ASIO_STANDALONE has_standalone)
    if(NOT has_standalone)
      set(err "group ${group_index} missing ASIO_STANDALONE: '${def_list}'")
    endif()
  endif()
  if(err STREQUAL "")
    fx02_has_define("${def_list}" ASIO_SEPARATE_COMPILATION has_separate)
    if(target_name STREQUAL "consumer_separate")
      if(NOT has_separate)
        set(err "group ${group_index} missing ASIO_SEPARATE_COMPILATION for separate mode: '${def_list}'")
      endif()
    else()
      if(has_separate)
        set(err "group ${group_index} defines ASIO_SEPARATE_COMPILATION in header-only mode: '${def_list}'")
      endif()
    endif()
  endif()
  set(${msg_var} "${err}" PARENT_SCOPE)
endfunction()

# Counts how many normalized absolute source paths equal the implementation TU.
function(fx02_count_impl sources_list out_count)
  set(count 0)
  foreach(raw IN LISTS sources_list)
    get_filename_component(abs_path "${raw}" ABSOLUTE)
    if(abs_path STREQUAL IMPL_SOURCE_NORM)
      math(EXPR count "${count} + 1")
    endif()
  endforeach()
  set(${out_count} ${count} PARENT_SCOPE)
endfunction()

# Target-level validator. Returns an empty out_error on success, otherwise a
# human-readable reason. Never throws on well-formed JSON; malformed JSON is
# reported as an error string rather than being mistaken for a rejection.
function(fx02_validate_target target_name target_json source_root build_dir out_error)
  set(err "")
  # ---- type ----
  string(JSON ttype ERROR_VARIABLE jerr GET "${target_json}" "type")
  if(jerr)
    set(${out_error} "${target_name}: invalid target JSON: ${jerr}" PARENT_SCOPE)
    return()
  endif()
  if(NOT ttype STREQUAL "EXECUTABLE")
    set(err "${target_name} is ${ttype}, expected EXECUTABLE")
  endif()

  # ---- sources ----
  set(src_abs_paths "")
  set(src_group_of "")
  set(src_count 0)
  if(err STREQUAL "")
    string(JSON src_count ERROR_VARIABLE jerr LENGTH "${target_json}" "sources")
    if(jerr)
      set(err "${target_name}: sources unreadable: ${jerr}")
    endif()
  endif()
  if(err STREQUAL "" AND src_count GREATER 0)
    math(EXPR last_src "${src_count} - 1")
    foreach(s RANGE ${last_src})
      string(JSON src_path GET "${target_json}" "sources" ${s} "path")
      fx02_normalize_path("${src_path}" "${source_root}" abs_path)
      list(APPEND src_abs_paths "${abs_path}")
      string(JSON gidx ERROR_VARIABLE jerr GET "${target_json}" "sources" ${s} "compileGroupIndex")
      if(jerr)
        set(gidx "-1")
      endif()
      list(APPEND src_group_of "${gidx}")
    endforeach()
  endif()

  # ---- compile groups ----
  if(err STREQUAL "")
    string(JSON cg_count ERROR_VARIABLE jerr LENGTH "${target_json}" "compileGroups")
    if(jerr)
      set(err "${target_name}: compileGroups unreadable: ${jerr}")
    elseif(cg_count EQUAL 0)
      set(err "${target_name} has no compile groups")
    endif()
  endif()
  set(covered_from_groups "")
  if(err STREQUAL "")
    math(EXPR last_cg "${cg_count} - 1")
    foreach(g RANGE ${last_cg})
      # fragments
      string(JSON frag_count LENGTH "${target_json}" "compileGroups" ${g} "compileCommandFragments")
      set(frag_text "")
      if(frag_count GREATER 0)
        math(EXPR last_frag "${frag_count} - 1")
        foreach(f RANGE ${last_frag})
          string(JSON frag GET "${target_json}" "compileGroups" ${g} "compileCommandFragments" ${f} "fragment")
          string(APPEND frag_text " ${frag}")
        endforeach()
      endif()
      # defines (raw entries; NAME=VALUE kept intact for parsing)
      string(JSON def_count LENGTH "${target_json}" "compileGroups" ${g} "defines")
      set(def_list "")
      if(def_count GREATER 0)
        math(EXPR last_def "${def_count} - 1")
        foreach(de RANGE ${last_def})
          string(JSON def GET "${target_json}" "compileGroups" ${g} "defines" ${de} "define")
          list(APPEND def_list "${def}")
        endforeach()
      endif()
      set(group_msg "")
      fx02_group_ok("${target_name}" ${g} "${frag_text}" "${def_list}" group_msg)
      if(NOT group_msg STREQUAL "")
        set(err "${target_name}: ${group_msg}")
        break()
      endif()
      # sourceIndexes -> normalized absolute paths covered by this group
      string(JSON gs_count ERROR_VARIABLE jerr LENGTH "${target_json}" "compileGroups" ${g} "sourceIndexes")
      if(jerr)
        set(err "${target_name}: group ${g} sourceIndexes unreadable: ${jerr}")
        break()
      endif()
      if(gs_count GREATER 0)
        math(EXPR last_gs "${gs_count} - 1")
        foreach(si RANGE ${last_gs})
          string(JSON sidx GET "${target_json}" "compileGroups" ${g} "sourceIndexes" ${si})
          if(sidx LESS 0 OR NOT sidx LESS src_count)
            set(err "${target_name}: group ${g} sourceIndexes entry ${sidx} out of range")
            break()
          endif()
          list(GET src_abs_paths ${sidx} src_abs)
          list(APPEND covered_from_groups "${src_abs}")
          # Cross-check: sources[sidx].compileGroupIndex must point back to g.
          list(GET src_group_of ${sidx} back_idx)
          if(NOT "${back_idx}" STREQUAL "${g}")
            set(err "${target_name}: source index ${sidx} (${src_abs}) has compileGroupIndex='${back_idx}' but is listed in group ${g}")
            break()
          endif()
        endforeach()
      endif()
      if(NOT err STREQUAL "")
        break()
      endif()
      message(STATUS "FX02 validate ${target_name} group ${g}: C++20+, ASIO_STANDALONE, defines='${def_list}', sources=${gs_count}")
    endforeach()
  endif()

  # ---- required consumer TUs must be present by normalized path and covered ----
  if(err STREQUAL "")
    set(required_tus
      "${CONSUMER_DIR}/main.cpp"
      "${ROOT_DIR}/tests/mmsg_instantiations.cpp"
      "${ROOT_DIR}/tests/composed_instantiations.cpp")
    foreach(required_raw IN LISTS required_tus)
      get_filename_component(required_abs "${required_raw}" ABSOLUTE)
      set(in_sources FALSE)
      foreach(cs IN LISTS src_abs_paths)
        if(cs STREQUAL required_abs)
          set(in_sources TRUE)
        endif()
      endforeach()
      if(NOT in_sources)
        set(err "${target_name} is missing required source ${required_abs}; sources=${src_abs_paths}")
        break()
      endif()
      set(in_compiled FALSE)
      foreach(cs IN LISTS covered_from_groups)
        if(cs STREQUAL required_abs)
          set(in_compiled TRUE)
        endif()
      endforeach()
      if(NOT in_compiled)
        set(err "${target_name} lists ${required_abs} in sources but it is not covered by any compile group")
        break()
      endif()
    endforeach()
  endif()

  # ---- implementation TU counts: in sources and in compiled coverage ----
  set(impl_src_count 0)
  set(impl_compiled_count 0)
  if(err STREQUAL "")
    fx02_count_impl("${src_abs_paths}" impl_src_count)
    fx02_count_impl("${covered_from_groups}" impl_compiled_count)
    # FX02-R3B: print the actual covered paths and both implementation counts
    # at this existing count point (no second counting path).
    message(STATUS "FX02 validate ${target_name} impl_tu=${IMPL_SOURCE_NORM} coverage=${impl_src_count}/${impl_compiled_count} sources=${impl_src_count} compiled=${impl_compiled_count} covered='${covered_from_groups}'")
    if(target_name STREQUAL "consumer_separate")
      if(NOT impl_src_count EQUAL 1 OR NOT impl_compiled_count EQUAL 1)
        set(err "${target_name} must include ${IMPL_SOURCE_NORM} exactly once in sources and compiled groups; sources=${impl_src_count} compiled=${impl_compiled_count}")
      endif()
    else()
      if(NOT impl_src_count EQUAL 0 OR NOT impl_compiled_count EQUAL 0)
        set(err "${target_name} must not include ${IMPL_SOURCE_NORM}; sources=${impl_src_count} compiled=${impl_compiled_count}")
      endif()
    endif()
  endif()

  # ---- artifact exists ----
  if(err STREQUAL "")
    string(JSON art_count ERROR_VARIABLE jerr LENGTH "${target_json}" "artifacts")
    if(jerr OR art_count EQUAL 0)
      set(err "${target_name} has no artifacts")
    else()
      string(JSON art_path GET "${target_json}" "artifacts" 0 "path")
      if(NOT IS_ABSOLUTE "${art_path}")
        get_filename_component(art_path_abs "${build_dir}/${art_path}" ABSOLUTE)
      else()
        set(art_path_abs "${art_path}")
      endif()
      if(NOT EXISTS "${art_path_abs}")
        set(err "${target_name} artifact missing: ${art_path_abs}")
      endif()
    endif()
  endif()

  set(${out_error} "${err}" PARENT_SCOPE)
endfunction()

# ---- minimal two-group target JSON builders for the self-check ----

# Builds a JSON target with two compile groups covering the three user TUs
# (+ src.cpp when `with_impl`). Each group is described by (std_flag,
# standalone_def, separate_def). separate_def may be "" (no macro).
function(fx02_make_target_json target_name with_impl g0_std g0_standalone g0_separate
                               g1_std g1_standalone g1_separate out_var)
  # source list: 0 main.cpp, 1 mmsg_instantiations.cpp, 2 composed_instantiations.cpp, (3 src.cpp)
  set(src0 "\"${CONSUMER_DIR}/main.cpp\"")
  set(src1 "\"${ROOT_DIR}/tests/mmsg_instantiations.cpp\"")
  set(src2 "\"${ROOT_DIR}/tests/composed_instantiations.cpp\"")
  set(sources "{\"path\": ${src0}, \"compileGroupIndex\": 0}, {\"path\": ${src1}, \"compileGroupIndex\": 1}, {\"path\": ${src2}, \"compileGroupIndex\": 1}")
  set(g0_srcs "0")
  set(g1_srcs "1, 2")
  if(with_impl)
    set(src3 "\"${IMPL_SOURCE_NORM}\"")
    set(sources "${sources}, {\"path\": ${src3}, \"compileGroupIndex\": 1}")
    set(g1_srcs "1, 2, 3")
  endif()
  function(fx02_defs_json std_flag standalone_def separate_def out)
    set(defs "")
    if(NOT "${standalone_def}" STREQUAL "")
      set(defs "\"${standalone_def}\"")
    endif()
    if(NOT "${separate_def}" STREQUAL "")
      if(NOT defs STREQUAL "")
        set(defs "${defs}, ")
      endif()
      set(defs "${defs}\"${separate_def}\"")
    endif()
    set(defs_json "")
    if(NOT defs STREQUAL "")
      set(defs_json "[\"${defs}\"]")
    endif()
    set(${out} "{\"compileCommandFragments\": [{\"fragment\": \"${std_flag}\"}], \"defines\": ${defs_json}, \"sourceIndexes\": [${ARGN}]}" PARENT_SCOPE)
  endfunction()
  # Build group JSONs inline (CMake functions cannot easily take variadic lists
  # here, so compose directly).
  set(g0_defs "")
  if(NOT "${g0_standalone}" STREQUAL "")
    set(g0_defs "{\"define\": \"${g0_standalone}\"}")
  endif()
  if(NOT "${g0_separate}" STREQUAL "")
    if(NOT g0_defs STREQUAL "")
      set(g0_defs "${g0_defs}, ")
    endif()
    set(g0_defs "${g0_defs}{\"define\": \"${g0_separate}\"}")
  endif()
  set(g1_defs "")
  if(NOT "${g1_standalone}" STREQUAL "")
    set(g1_defs "{\"define\": \"${g1_standalone}\"}")
  endif()
  if(NOT "${g1_separate}" STREQUAL "")
    if(NOT g1_defs STREQUAL "")
      set(g1_defs "${g1_defs}, ")
    endif()
    set(g1_defs "${g1_defs}{\"define\": \"${g1_separate}\"}")
  endif()
  set(json "{\"name\": \"${target_name}\", \"type\": \"EXECUTABLE\", \"sources\": [${sources}], \"compileGroups\": [{\"compileCommandFragments\": [{\"fragment\": \"${g0_std}\"}], \"defines\": [${g0_defs}], \"sourceIndexes\": [${g0_srcs}]}, {\"compileCommandFragments\": [{\"fragment\": \"${g1_std}\"}], \"defines\": [${g1_defs}], \"sourceIndexes\": [${g1_srcs}]}], \"artifacts\": [{\"path\": \"${CONFIG}/dummy\"}]}")
  set(${out_var} "${json}" PARENT_SCOPE)
endfunction()

# Self-check the target-level validator with minimal two-group target JSONs.
# First prove the normal separate and header-only targets are accepted, then
# change exactly one item per sample and check the rejection reason.
function(fx02_self_check)
  # Create a dummy artifact file that the synthetic targets reference.
  set(dummy_dir "${BASE_DIR}/selfcheck")
  file(MAKE_DIRECTORY "${dummy_dir}/${CONFIG}")
  file(WRITE "${dummy_dir}/${CONFIG}/dummy" "selfcheck\n")

  # A small wrapper to point artifact paths at the dummy file.
  function(fx02_patch_artifact json out_var)
    string(REPLACE "\"path\": \"${CONFIG}/dummy\"" "\"path\": \"${dummy_dir}/${CONFIG}/dummy\"" patched "${json}")
    set(${out_var} "${patched}" PARENT_SCOPE)
  endfunction()

  set(pass 0)
  set(total 0)
  macro(fx02_expect name target_name expect_ok json)
    math(EXPR total "${total} + 1")
    fx02_validate_target("${target_name}" "${json}" "${CONSUMER_DIR}" "${dummy_dir}" verr)
    set(got_ok FALSE)
    if(verr STREQUAL "")
      set(got_ok TRUE)
    endif()
    if("${got_ok}" STREQUAL "${expect_ok}")
      math(EXPR pass "${pass} + 1")
      message(STATUS "FX02 selfcheck [${name}] expected=${expect_ok} actual=${got_ok} reason='${verr}'")
    else()
      message(FATAL_ERROR "FX02 selfcheck [${name}] expected=${expect_ok} actual=${got_ok} reason='${verr}'")
    endif()
  endmacro()

  # ---- positive controls ----
  fx02_make_target_json("consumer_separate" TRUE "-std:c++20" "ASIO_STANDALONE" "ASIO_SEPARATE_COMPILATION"
                        "-std:c++20" "ASIO_STANDALONE" "ASIO_SEPARATE_COMPILATION" j)
  fx02_patch_artifact("${j}" j)
  fx02_expect("good-separate" "consumer_separate" TRUE "${j}")

  fx02_make_target_json("consumer_header_only" FALSE "-std:c++20" "ASIO_STANDALONE" ""
                        "-std:c++20" "ASIO_STANDALONE" "" j)
  fx02_patch_artifact("${j}" j)
  fx02_expect("good-header-only" "consumer_header_only" TRUE "${j}")

  fx02_make_target_json("consumer" FALSE "-std:c++20" "ASIO_STANDALONE" ""
                        "-std:c++20" "ASIO_STANDALONE" "" j)
  fx02_patch_artifact("${j}" j)
  fx02_expect("good-consumer" "consumer" TRUE "${j}")

  # Positive: ASIO_STANDALONE=1 is a valid defined() form.
  fx02_make_target_json("consumer_header_only" FALSE "-std:c++20" "ASIO_STANDALONE=1" ""
                        "-std:c++20" "ASIO_STANDALONE=1" "" j)
  fx02_patch_artifact("${j}" j)
  fx02_expect("good-standalone-eq1" "consumer_header_only" TRUE "${j}")

  # ---- negative samples (one item changed each) ----
  # 1. Only the second group lacks ASIO_SEPARATE_COMPILATION.
  fx02_make_target_json("consumer_separate" TRUE "-std:c++20" "ASIO_STANDALONE" "ASIO_SEPARATE_COMPILATION"
                        "-std:c++20" "ASIO_STANDALONE" "" j)
  fx02_patch_artifact("${j}" j)
  fx02_expect("bad-second-group-missing-macro" "consumer_separate" FALSE "${j}")
  if(NOT verr MATCHES "group 1 missing ASIO_SEPARATE_COMPILATION")
    message(FATAL_ERROR "FX02 selfcheck [bad-second-group-missing-macro] wrong reason: ${verr}")
  endif()

  # 2. C++17 in one group.
  fx02_make_target_json("consumer_separate" TRUE "-std:c++20" "ASIO_STANDALONE" "ASIO_SEPARATE_COMPILATION"
                        "-std:c++17" "ASIO_STANDALONE" "ASIO_SEPARATE_COMPILATION" j)
  fx02_patch_artifact("${j}" j)
  fx02_expect("bad-cxx17" "consumer_separate" FALSE "${j}")
  if(NOT verr MATCHES "group 1 lacks C\\+\\+20")
    message(FATAL_ERROR "FX02 selfcheck [bad-cxx17] wrong reason: ${verr}")
  endif()

  # 3. Implementation count 0 in separate.
  fx02_make_target_json("consumer_separate" FALSE "-std:c++20" "ASIO_STANDALONE" "ASIO_SEPARATE_COMPILATION"
                        "-std:c++20" "ASIO_STANDALONE" "ASIO_SEPARATE_COMPILATION" j)
  fx02_patch_artifact("${j}" j)
  fx02_expect("bad-impl-count-0" "consumer_separate" FALSE "${j}")
  if(NOT verr MATCHES "exactly once")
    message(FATAL_ERROR "FX02 selfcheck [bad-impl-count-0] wrong reason: ${verr}")
  endif()

  # 4. Implementation count 2 in separate (same path listed twice).
  set(j2 "${j}")
  string(REPLACE "\"sources\": [" "\"sources\": [{\"path\": \"${IMPL_SOURCE_NORM}\", \"compileGroupIndex\": 1}, " j2 "${j2}")
  string(REPLACE "\"sourceIndexes\": [1, 2, 3]" "\"sourceIndexes\": [1, 2, 3, 4]" j2 "${j2}")
  # Rebuild properly: 5 sources, group 1 covers 1,2,3,4 (indices shifted by 1).
  fx02_make_target_json("consumer_separate" TRUE "-std:c++20" "ASIO_STANDALONE" "ASIO_SEPARATE_COMPILATION"
                        "-std:c++20" "ASIO_STANDALONE" "ASIO_SEPARATE_COMPILATION" j)
  string(REPLACE "\"sources\": [{\"path\": \"${CONSUMER_DIR}/main.cpp\", \"compileGroupIndex\": 0}, {\"path\": \"${ROOT_DIR}/tests/mmsg_instantiations.cpp\", \"compileGroupIndex\": 1}, {\"path\": \"${ROOT_DIR}/tests/composed_instantiations.cpp\", \"compileGroupIndex\": 1}, {\"path\": \"${IMPL_SOURCE_NORM}\", \"compileGroupIndex\": 1}]"
                 "\"sources\": [{\"path\": \"${CONSUMER_DIR}/main.cpp\", \"compileGroupIndex\": 0}, {\"path\": \"${ROOT_DIR}/tests/mmsg_instantiations.cpp\", \"compileGroupIndex\": 1}, {\"path\": \"${ROOT_DIR}/tests/composed_instantiations.cpp\", \"compileGroupIndex\": 1}, {\"path\": \"${IMPL_SOURCE_NORM}\", \"compileGroupIndex\": 1}, {\"path\": \"${IMPL_SOURCE_NORM}\", \"compileGroupIndex\": 1}]" j "${j}")
  string(REPLACE "\"sourceIndexes\": [1, 2, 3]" "\"sourceIndexes\": [1, 2, 3, 4]" j "${j}")
  fx02_patch_artifact("${j}" j)
  fx02_expect("bad-impl-count-2" "consumer_separate" FALSE "${j}")
  if(NOT verr MATCHES "exactly once")
    message(FATAL_ERROR "FX02 selfcheck [bad-impl-count-2] wrong reason: ${verr}")
  endif()

  # 5. Source listed but not compiled: main.cpp's compileGroupIndex points to a
  #    group that does not list it (removed from group 0 sourceIndexes).
  fx02_make_target_json("consumer_header_only" FALSE "-std:c++20" "ASIO_STANDALONE" ""
                        "-std:c++20" "ASIO_STANDALONE" "" j)
  string(REPLACE "\"sourceIndexes\": [0]" "\"sourceIndexes\": []" j "${j}")
  fx02_patch_artifact("${j}" j)
  fx02_expect("bad-listed-not-compiled" "consumer_header_only" FALSE "${j}")
  if(NOT verr MATCHES "main[.]cpp" OR NOT verr MATCHES "not covered by any compile group"
      OR verr MATCHES "sources=1 compiled=0")
    message(FATAL_ERROR "FX02 selfcheck [bad-listed-not-compiled] wrong reason: ${verr}")
  endif()

  # 5b. FX02-R3B: separate target lists the specified src.cpp in `sources`
  #     once but removes it from the owning group's `sourceIndexes` (so it is
  #     not compiled). The three user TUs, both groups' standards/macros and
  #     the artifact stay untouched; only the implementation coverage differs.
  fx02_make_target_json("consumer_separate" TRUE "-std:c++20" "ASIO_STANDALONE" "ASIO_SEPARATE_COMPILATION"
                        "-std:c++20" "ASIO_STANDALONE" "ASIO_SEPARATE_COMPILATION" j)
  string(JSON sep_src_count LENGTH "${j}" "sources")
  set(sep_idx -1)
  set(sep_group -1)
  if(sep_src_count GREATER 0)
    math(EXPR sep_last "${sep_src_count} - 1")
    foreach(si RANGE ${sep_last})
      string(JSON sep_path GET "${j}" "sources" ${si} "path")
      fx02_normalize_path("${sep_path}" "${CONSUMER_DIR}" sep_abs)
      if(sep_abs STREQUAL IMPL_SOURCE_NORM)
        set(sep_idx ${si})
        string(JSON sep_group GET "${j}" "sources" ${si} "compileGroupIndex")
      endif()
    endforeach()
  endif()
  if(sep_idx LESS 0 OR sep_group LESS 0)
    message(FATAL_ERROR "FX02 selfcheck [bad-separate-listed-not-compiled] cannot locate ${IMPL_SOURCE_NORM} in separate sources (idx=${sep_idx} group=${sep_group})")
  endif()
  string(JSON sep_gcount LENGTH "${j}" "compileGroups" ${sep_group} "sourceIndexes")
  math(EXPR sep_glast "${sep_gcount} - 1")
  set(sep_kept "")
  foreach(gi RANGE ${sep_glast})
    string(JSON sep_entry GET "${j}" "compileGroups" ${sep_group} "sourceIndexes" ${gi})
    if(NOT sep_entry EQUAL sep_idx)
      if(sep_kept STREQUAL "")
        set(sep_kept "${sep_entry}")
      else()
        set(sep_kept "${sep_kept}, ${sep_entry}")
      endif()
    endif()
  endforeach()
  string(JSON j SET "${j}" "compileGroups" ${sep_group} "sourceIndexes" "[${sep_kept}]")
  fx02_patch_artifact("${j}" j)
  fx02_expect("bad-separate-listed-not-compiled" "consumer_separate" FALSE "${j}")
  string(FIND "${verr}" "${IMPL_SOURCE_NORM}" sep_path_pos)
  if(NOT verr MATCHES "consumer_separate" OR sep_path_pos EQUAL -1
      OR NOT verr MATCHES "sources=1 compiled=0")
    message(FATAL_ERROR "FX02 selfcheck [bad-separate-listed-not-compiled] wrong reason: ${verr}")
  endif()

  # 6. Header-only mixing the implementation TU.
  fx02_make_target_json("consumer_header_only" TRUE "-std:c++20" "ASIO_STANDALONE" ""
                        "-std:c++20" "ASIO_STANDALONE" "" j)
  fx02_patch_artifact("${j}" j)
  fx02_expect("bad-header-only-impl" "consumer_header_only" FALSE "${j}")
  if(NOT verr MATCHES "must not include")
    message(FATAL_ERROR "FX02 selfcheck [bad-header-only-impl] wrong reason: ${verr}")
  endif()

  # 7. Header-only with ASIO_SEPARATE_COMPILATION=0 (defined() semantics).
  fx02_make_target_json("consumer_header_only" FALSE "-std:c++20" "ASIO_STANDALONE" ""
                        "-std:c++20" "ASIO_STANDALONE" "ASIO_SEPARATE_COMPILATION=0" j)
  fx02_patch_artifact("${j}" j)
  fx02_expect("bad-header-only-separate-eq0" "consumer_header_only" FALSE "${j}")
  if(NOT verr MATCHES "defines ASIO_SEPARATE_COMPILATION")
    message(FATAL_ERROR "FX02 selfcheck [bad-header-only-separate-eq0] wrong reason: ${verr}")
  endif()

  # 8. Same file name at a different path (a decoy src.cpp elsewhere).
  set(decoy "${dummy_dir}/src.cpp")
  file(WRITE "${decoy}" "// decoy\n")
  fx02_make_target_json("consumer_separate" TRUE "-std:c++20" "ASIO_STANDALONE" "ASIO_SEPARATE_COMPILATION"
                        "-std:c++20" "ASIO_STANDALONE" "ASIO_SEPARATE_COMPILATION" j)
  string(REPLACE "\"path\": \"${IMPL_SOURCE_NORM}\"" "\"path\": \"${decoy}\"" j "${j}")
  fx02_patch_artifact("${j}" j)
  fx02_expect("bad-same-name-other-path" "consumer_separate" FALSE "${j}")
  if(NOT verr MATCHES "exactly once")
    message(FATAL_ERROR "FX02 selfcheck [bad-same-name-other-path] wrong reason: ${verr}")
  endif()

  # 9. Missing required consumer TU (mmsg_instantiations.cpp removed).
  fx02_make_target_json("consumer_header_only" FALSE "-std:c++20" "ASIO_STANDALONE" ""
                        "-std:c++20" "ASIO_STANDALONE" "" j)
  string(REPLACE "{\"path\": \"${ROOT_DIR}/tests/mmsg_instantiations.cpp\", \"compileGroupIndex\": 1}, " "" j "${j}")
  string(REPLACE "\"sourceIndexes\": [1, 2]" "\"sourceIndexes\": [1]" j "${j}")
  fx02_patch_artifact("${j}" j)
  fx02_expect("bad-missing-required-tu" "consumer_header_only" FALSE "${j}")
  if(NOT verr MATCHES "missing required source")
    message(FATAL_ERROR "FX02 selfcheck [bad-missing-required-tu] wrong reason: ${verr}")
  endif()

  # 10. Missing ASIO_STANDALONE in one group.
  fx02_make_target_json("consumer" FALSE "-std:c++20" "ASIO_STANDALONE" ""
                        "-std:c++20" "" "" j)
  fx02_patch_artifact("${j}" j)
  fx02_expect("bad-missing-standalone" "consumer" FALSE "${j}")
  if(NOT verr MATCHES "missing ASIO_STANDALONE")
    message(FATAL_ERROR "FX02 selfcheck [bad-missing-standalone] wrong reason: ${verr}")
  endif()

  # 11. Malformed JSON must be reported as an error (not accepted).
  fx02_expect("bad-malformed-json" "consumer" FALSE "{not json")

  message(STATUS "FX02 selfcheck summary: ${pass}/${total} matched")
endfunction()

fx02_self_check()

function(fx02_run)
  cmake_parse_arguments(ARG "" "NAME;TESTING;MODE" "" ${ARGN})
  set(dir "${BASE_DIR}/${ARG_NAME}")
  if(EXISTS "${dir}")
    file(GLOB existing "${dir}/*")
    if(existing)
      message(FATAL_ERROR "${dir} is not empty; use a new directory")
    endif()
  endif()
  file(MAKE_DIRECTORY "${dir}/.cmake/api/v1/query")
  file(WRITE "${dir}/.cmake/api/v1/query/codemodel-v2" "")

  set(configure_args
    -S "${CONSUMER_DIR}" -B "${dir}"
    -G "${GENERATOR}")
  if(NOT "${GENERATOR_PLATFORM}" STREQUAL "")
    list(APPEND configure_args -A "${GENERATOR_PLATFORM}")
  endif()
  if(GENERATOR_TOOLSET)
    list(APPEND configure_args -T "${GENERATOR_TOOLSET}")
  endif()
  if(GENERATOR_INSTANCE)
    list(APPEND configure_args "-DCMAKE_GENERATOR_INSTANCE=${GENERATOR_INSTANCE}")
  endif()
  if(CXX_COMPILER)
    list(APPEND configure_args "-DTEST_CXX_COMPILER=${CXX_COMPILER}")
    if(NOT GENERATOR MATCHES "Visual Studio|Xcode")
      list(APPEND configure_args "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}")
    endif()
  endif()
  list(APPEND configure_args "-DBUILD_TESTING=${ARG_TESTING}")
  if(ARG_MODE STREQUAL "explicit")
    list(APPEND configure_args "-DMMSG_ASIO_INCLUDE_DIR=${ASIO_INCLUDE_DIR}")
  endif()
  if(NOT IS_MULTI_CONFIG)
    list(APPEND configure_args "-DCMAKE_BUILD_TYPE=${CONFIG}")
  endif()

  message(STATUS "FX02 [${ARG_NAME}] configure: ${configure_args}")
  execute_process(COMMAND "${CMAKE_COMMAND}" ${configure_args}
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FX02 [${ARG_NAME}] configure failed:\n${out}\n${err}")
  endif()
  if(CXX_COMPILER)
    message(STATUS "FX02 [${ARG_NAME}] compiler matched: ${CXX_COMPILER}")
  endif()
  execute_process(COMMAND "${CMAKE_COMMAND}" --install "${dir}" --config "${CONFIG}"
      --prefix "${dir}/install-check"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT rc STREQUAL "0" OR EXISTS "${dir}/install-check")
    message(FATAL_ERROR "FX02 [${ARG_NAME}] expected no subproject installation:\n${out}\n${err}")
  endif()

  # Verify Asio include resolution in CMakeCache.txt without polluting the
  # user cache entry in default mode.
  file(READ "${dir}/CMakeCache.txt" cache_txt)
  if(ARG_MODE STREQUAL "explicit")
    if(NOT cache_txt MATCHES "MMSG_ASIO_INCLUDE_DIR:(PATH|STRING)=([^\r\n]+)")
      message(FATAL_ERROR "FX02 [${ARG_NAME}] MMSG_ASIO_INCLUDE_DIR missing from CMakeCache.txt")
    endif()
    set(user_include "${CMAKE_MATCH_2}")
    file(REAL_PATH "${user_include}" user_include_abs)
    if(NOT user_include_abs STREQUAL ASIO_INCLUDE_DIR)
      message(FATAL_ERROR "FX02 [${ARG_NAME}] user MMSG_ASIO_INCLUDE_DIR ${user_include_abs} != ${ASIO_INCLUDE_DIR}")
    endif()
  else()
    if(cache_txt MATCHES "MMSG_ASIO_INCLUDE_DIR:(PATH|STRING)=([^\r\n]+)")
      message(FATAL_ERROR
        "FX02 [${ARG_NAME}] default mode polluted user cache MMSG_ASIO_INCLUDE_DIR='${CMAKE_MATCH_2}'")
    endif()
  endif()
  if(NOT cache_txt MATCHES "MMSG_RESOLVED_ASIO_INCLUDE_DIR:INTERNAL=([^\r\n]+)")
    message(FATAL_ERROR "FX02 [${ARG_NAME}] MMSG_RESOLVED_ASIO_INCLUDE_DIR missing from CMakeCache.txt")
  endif()
  set(resolved_include "${CMAKE_MATCH_1}")
  file(REAL_PATH "${resolved_include}" resolved_include_abs)
  if(NOT resolved_include_abs STREQUAL ASIO_INCLUDE_DIR)
    message(FATAL_ERROR "FX02 [${ARG_NAME}] resolved Asio include ${resolved_include_abs} != ${ASIO_INCLUDE_DIR}")
  endif()
  # The requested configuration must be the one that was actually configured.
  if(IS_MULTI_CONFIG)
    if(NOT cache_txt MATCHES "CMAKE_GENERATOR:INTERNAL=([^\r\n]+)")
      message(FATAL_ERROR "FX02 [${ARG_NAME}] CMAKE_GENERATOR missing from CMakeCache.txt")
    endif()
    if(NOT CMAKE_MATCH_1 STREQUAL GENERATOR)
      message(FATAL_ERROR "FX02 [${ARG_NAME}] generator ${CMAKE_MATCH_1} != ${GENERATOR}")
    endif()
  else()
    if(NOT cache_txt MATCHES "CMAKE_BUILD_TYPE:STRING=([^\r\n]+)")
      message(FATAL_ERROR "FX02 [${ARG_NAME}] CMAKE_BUILD_TYPE missing from CMakeCache.txt")
    endif()
    if(NOT CMAKE_MATCH_1 STREQUAL CONFIG)
      message(FATAL_ERROR "FX02 [${ARG_NAME}] configured build type ${CMAKE_MATCH_1} != ${CONFIG}")
    endif()
  endif()
  message(STATUS "FX02 [${ARG_NAME}] resolved MMSG_ASIO_INCLUDE_DIR=${resolved_include_abs} config=${CONFIG}")

  # Build the selected configuration. For OFF this only proves the targets
  # still build.
  execute_process(COMMAND "${CMAKE_COMMAND}" --build "${dir}" --config "${CONFIG}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FX02 [${ARG_NAME}] build (${CONFIG}) failed:\n${out}\n${err}")
  endif()

  # CTest list: no mmsg.* subproject tests may leak.
  execute_process(COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${dir}" -C "${CONFIG}" -N
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "FX02 [${ARG_NAME}] ctest -N failed:\n${out}\n${err}")
  endif()
  if(out MATCHES "mmsg[.]")
    message(FATAL_ERROR "FX02 [${ARG_NAME}] leaked mmsg.* tests:\n${out}")
  endif()
  string(REGEX MATCHALL "Test +#[0-9]+:" listed "${out}")
  list(LENGTH listed listed_count)
  if(ARG_TESTING STREQUAL "ON")
    if(NOT listed_count EQUAL 3)
      message(FATAL_ERROR "FX02 [${ARG_NAME}] expected 3 consumer tests, got ${listed_count}:\n${out}")
    endif()
    foreach(expected consumer.loopback consumer.header_only consumer.separate)
      if(NOT out MATCHES "${expected}")
        message(FATAL_ERROR "FX02 [${ARG_NAME}] missing test ${expected}:\n${out}")
      endif()
    endforeach()
    execute_process(COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${dir}" -C "${CONFIG}"
        --no-tests=error --output-on-failure
      RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT rc EQUAL 0)
      message(FATAL_ERROR "FX02 [${ARG_NAME}] ctest (${CONFIG}) failed:\n${out}\n${err}")
    endif()
    message(STATUS "FX02 [${ARG_NAME}] ctest (${CONFIG}): 3/3 passed")
  else()
    if(NOT listed_count EQUAL 0)
      message(FATAL_ERROR "FX02 [${ARG_NAME}] BUILD_TESTING=OFF registered ${listed_count} tests:\n${out}")
    endif()
    message(STATUS "FX02 [${ARG_NAME}] ctest -N (${CONFIG}): 0 tests (OFF; not run)")
  endif()

  # Codemodel checks through the target-level validator.
  file(GLOB reply_index "${dir}/.cmake/api/v1/reply/index-*.json")
  list(LENGTH reply_index reply_index_count)
  if(NOT reply_index_count EQUAL 1)
    message(FATAL_ERROR "FX02 [${ARG_NAME}] expected one File API index, got ${reply_index_count}")
  endif()
  file(READ "${reply_index}" index_json)
  string(JSON codemodel_file GET "${index_json}" "reply" "codemodel-v2" "jsonFile")
  file(READ "${dir}/.cmake/api/v1/reply/${codemodel_file}" codemodel_json)

  string(JSON config_count LENGTH "${codemodel_json}" "configurations")
  set(cfg_index -1)
  math(EXPR last_cfg "${config_count} - 1")
  foreach(ci RANGE ${last_cfg})
    string(JSON cfg_name GET "${codemodel_json}" "configurations" ${ci} "name")
    if(cfg_name STREQUAL CONFIG)
      set(cfg_index ${ci})
    endif()
  endforeach()
  if(cfg_index LESS 0)
    message(FATAL_ERROR "FX02 [${ARG_NAME}] configuration ${CONFIG} not found in codemodel")
  endif()
  string(JSON target_count LENGTH "${codemodel_json}" "configurations" ${cfg_index} "targets")
  string(JSON src_dir GET "${codemodel_json}" "paths" "source")
  if(NOT IS_ABSOLUTE "${src_dir}")
    get_filename_component(src_dir "${dir}/${src_dir}" ABSOLUTE)
  endif()

  set(found_consumer FALSE)
  set(found_header_only FALSE)
  set(found_separate FALSE)
  math(EXPR last_target "${target_count} - 1")
  foreach(i RANGE ${last_target})
    string(JSON tname GET "${codemodel_json}" "configurations" ${cfg_index} "targets" ${i} "name")
    if(NOT tname STREQUAL "consumer" AND NOT tname STREQUAL "consumer_header_only"
        AND NOT tname STREQUAL "consumer_separate")
      continue()
    endif()
    string(JSON tfile GET "${codemodel_json}" "configurations" ${cfg_index} "targets" ${i} "jsonFile")
    file(READ "${dir}/.cmake/api/v1/reply/${tfile}" target_json)
    set(verr "")
    fx02_validate_target("${tname}" "${target_json}" "${src_dir}" "${dir}" verr)
    if(NOT verr STREQUAL "")
      message(FATAL_ERROR "FX02 [${ARG_NAME}] ${verr}")
    endif()
    # Verify every compile group actually includes the expected pinned Asio directory.
    string(JSON cg_count LENGTH "${target_json}" "compileGroups")
    math(EXPR last_cg "${cg_count} - 1")
    foreach(cg RANGE ${last_cg})
      string(JSON inc_count ERROR_VARIABLE inc_jerr LENGTH "${target_json}" "compileGroups" ${cg} "includes")
      if(inc_jerr OR inc_count EQUAL 0)
        message(FATAL_ERROR "FX02 [${ARG_NAME}] ${tname} group ${cg} has no includes in codemodel")
      endif()
      set(group_has_asio FALSE)
      math(EXPR last_inc "${inc_count} - 1")
      foreach(ii RANGE ${last_inc})
        string(JSON inc_path GET "${target_json}" "compileGroups" ${cg} "includes" ${ii} "path")
        file(TO_CMAKE_PATH "${inc_path}" inc_path_cmake)
        file(REAL_PATH "${inc_path_cmake}" inc_path_abs)
        if(inc_path_abs STREQUAL ASIO_INCLUDE_DIR)
          set(group_has_asio TRUE)
        endif()
      endforeach()
      if(NOT group_has_asio)
        message(FATAL_ERROR
          "FX02 [${ARG_NAME}] ${tname} group ${cg} codemodel includes do not contain ${ASIO_INCLUDE_DIR}")
      endif()
    endforeach()
    string(JSON art_path GET "${target_json}" "artifacts" 0 "path")
    if(NOT IS_ABSOLUTE "${art_path}")
      get_filename_component(art_path "${dir}/${art_path}" ABSOLUTE)
    endif()
    if(tname STREQUAL "consumer")
      set(found_consumer TRUE)
    elseif(tname STREQUAL "consumer_header_only")
      set(found_header_only TRUE)
    else()
      set(found_separate TRUE)
    endif()
    message(STATUS "FX02 [${ARG_NAME}] ${tname}: config=${CONFIG} validated, artifact=${art_path}")
  endforeach()
  if(NOT found_consumer OR NOT found_header_only OR NOT found_separate)
    message(FATAL_ERROR "FX02 [${ARG_NAME}] missing consumer targets: consumer=${found_consumer} header_only=${found_header_only} separate=${found_separate}")
  endif()
endfunction()

fx02_run(NAME default-on TESTING ON MODE default)
fx02_run(NAME default-off TESTING OFF MODE default)
fx02_run(NAME explicit-on TESTING ON MODE explicit)
fx02_run(NAME explicit-off TESTING OFF MODE explicit)

message(STATUS "FX02 PASS: default-on, default-off, explicit-on, explicit-off (config=${CONFIG})")
