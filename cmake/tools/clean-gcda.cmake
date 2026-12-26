# Remove old coverage counter files before running a fresh coverage build.

if(NOT DEFINED ROOT)
    message(FATAL_ERROR "ROOT must be set to the repository root")
endif()

file(GLOB_RECURSE _gcda "${ROOT}/build/coverage/*.gcda")
if(_gcda)
    file(REMOVE ${_gcda})
endif()
