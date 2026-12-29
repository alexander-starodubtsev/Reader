# Cross-platform clang-tidy helper.
#
# Usage:
#   cmake -DROOT=<repo-root> -DBUILD_DIR=<build-dir> [-DFIX=ON] \
#         -P cmake/tools/lint.cmake
#
# Runs clang-tidy only on project sources (src/, include/, tests/) and limits
# diagnostics to project files, so external/ dependencies stay quiet.

if(NOT DEFINED ROOT)
    message(FATAL_ERROR "ROOT must be set to the repository root")
endif()

if(NOT DEFINED BUILD_DIR)
    set(BUILD_DIR "${ROOT}/build/tests")
endif()

file(TO_CMAKE_PATH "${ROOT}" _root_posix)

# Strip a trailing slash so the regex anchor is stable.
string(REGEX REPLACE "/+$" "" _root_posix "${_root_posix}")

# Escape regex metacharacters in the project path (e.g. "C++" in the local
# checkout path) before embedding it in the filter regex.
set(_root_regex "${_root_posix}")
foreach(_char IN ITEMS "." "+" "*" "?" "[" "]" "(" ")" "{" "}" "^" "$" "|")
    string(REPLACE "${_char}" "\\${_char}" _root_regex "${_root_regex}")
endforeach()

set(_files_regex "^${_root_regex}/(src|include|tests)/.*\\.(c|cc|cpp|cxx)$")
set(_header_filter "${_root_regex}/(src|include|tests)/.*")

set(_roots src include tests)
set(_extensions c cc cpp cxx)
set(_files "")
foreach(_root IN LISTS _roots)
    foreach(_ext IN LISTS _extensions)
        file(GLOB_RECURSE _found "${_root_posix}/${_root}/*.${_ext}")
        list(APPEND _files ${_found})
    endforeach()
endforeach()
list(SORT _files)

if(NOT _files)
    message(STATUS "No C/C++ source files found")
    return()
endif()

set(_explicit_files "")
if(DEFINED FILES AND NOT FILES STREQUAL "")
    string(REPLACE " " ";" _requested "${FILES}")
    foreach(_file IN LISTS _requested)
        if(NOT IS_ABSOLUTE "${_file}")
            set(_file "${ROOT}/${_file}")
        endif()
        list(APPEND _explicit_files "${_file}")
    endforeach()
endif()

find_program(_run_clang_tidy NAMES run-clang-tidy run-clang-tidy.py)

if(_explicit_files)
    # Pre-commit passes only staged files; run clang-tidy directly on them.
    set(_command
        clang-tidy
        -p "${BUILD_DIR}"
        --header-filter "${_header_filter}"
        --quiet
    )
    if(FIX)
        list(APPEND _command --fix)
    endif()
    list(APPEND _command ${_explicit_files})
elseif(_run_clang_tidy)
    include(ProcessorCount)
    ProcessorCount(_jobs)
    if(_jobs EQUAL 0)
        set(_jobs 1)
    endif()

    set(_command
        "${_run_clang_tidy}"
        -p "${BUILD_DIR}"
        -header-filter "${_header_filter}"
        -j "${_jobs}"
        -quiet
    )
    if(FIX)
        list(APPEND _command -fix)
    endif()
    list(APPEND _command "${_files_regex}")
else()
    set(_command
        clang-tidy
        -p "${BUILD_DIR}"
        --header-filter "${_header_filter}"
        --quiet
    )
    if(FIX)
        list(APPEND _command --fix)
    endif()
    list(APPEND _command ${_files})
endif()

execute_process(
    COMMAND ${_command}
    RESULT_VARIABLE _result
)

if(NOT _result EQUAL 0)
    message(FATAL_ERROR "clang-tidy failed with exit code ${_result}")
endif()
