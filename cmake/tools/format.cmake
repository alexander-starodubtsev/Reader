# Cross-platform source formatting helper.
#
# Usage:
#   cmake -DROOT=<repo-root> [-DCHECK_FORMAT=ON] -P cmake/tools/format.cmake
#
# Formats (or checks) all C/C++ sources and headers under src/, include/ and
# tests/. External dependencies are intentionally not touched.

if(NOT DEFINED ROOT)
    message(FATAL_ERROR "ROOT must be set to the repository root")
endif()

set(_roots src include tests)
set(_extensions c cc cpp cxx h hh hpp hxx)
set(_files "")

foreach(_root IN LISTS _roots)
    foreach(_ext IN LISTS _extensions)
        file(GLOB_RECURSE _found "${ROOT}/${_root}/*.${_ext}")
        list(APPEND _files ${_found})
    endforeach()
endforeach()

list(SORT _files)

if(NOT _files)
    message(STATUS "No C/C++ source files found")
    return()
endif()

if(DEFINED CLANG_FORMAT AND NOT CLANG_FORMAT STREQUAL "")
    set(_clang_format "${CLANG_FORMAT}")
else()
    # Formatting is pinned to clang-format 19 (see .pre-commit-config.yaml);
    # prefer the versioned binary when it is installed alongside an older default.
    find_program(_clang_format NAMES clang-format-19 clang-format)
endif()

if(NOT _clang_format)
    message(FATAL_ERROR "clang-format not found in PATH")
endif()

if(CHECK_FORMAT)
    set(_args --dry-run --Werror)
else()
    set(_args -i)
endif()

execute_process(
    COMMAND "${_clang_format}" ${_args} ${_files}
    RESULT_VARIABLE _result
)

if(NOT _result EQUAL 0)
    message(FATAL_ERROR "clang-format failed with exit code ${_result}")
endif()
