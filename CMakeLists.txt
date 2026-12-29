cmake_minimum_required(VERSION 4.0)

project(Reader
    VERSION 1.0.0
    DESCRIPTION "Audio Reader"
    LANGUAGES CXX
)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Shared libraries (reader_capi) link the static core libraries.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# ============================================
# C++ Standard
# ============================================

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ============================================
# Options
# ============================================

option(READER_BUILD_TESTS "Build tests" OFF)
option(READER_BUILD_DOCS "Build documentation" OFF)
option(READER_ENABLE_COVERAGE "Enable code coverage (GCC only)" OFF)
option(READER_ENABLE_ASAN "Enable AddressSanitizer" OFF)
option(READER_ENABLE_UBSAN "Enable UndefinedBehaviorSanitizer" OFF)
option(READER_ENABLE_TSAN "Enable ThreadSanitizer" OFF)
option(READER_ENABLE_MSAN "Enable MemorySanitizer (Clang only)" OFF)

# ============================================
# Sanitizers
# ============================================

if(READER_ENABLE_TSAN AND
   (READER_ENABLE_ASAN OR READER_ENABLE_UBSAN OR READER_ENABLE_MSAN))
    message(FATAL_ERROR "ThreadSanitizer cannot be combined with ASan, UBSan, or MSan")
endif()

if(READER_ENABLE_MSAN AND (READER_ENABLE_ASAN OR READER_ENABLE_UBSAN))
    message(FATAL_ERROR "MemorySanitizer cannot be combined with ASan or UBSan")
endif()

set(READER_SANITIZER_FLAGS "")

if(READER_ENABLE_ASAN)
    list(APPEND READER_SANITIZER_FLAGS -fsanitize=address -fno-omit-frame-pointer)
endif()

if(READER_ENABLE_UBSAN)
    list(APPEND READER_SANITIZER_FLAGS -fsanitize=undefined -fno-omit-frame-pointer)
endif()

if(READER_ENABLE_TSAN)
    list(APPEND READER_SANITIZER_FLAGS -fsanitize=thread -fno-omit-frame-pointer)
endif()

if(READER_ENABLE_MSAN)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "MemorySanitizer requires Clang")
    endif()
    list(APPEND READER_SANITIZER_FLAGS -fsanitize=memory -fno-omit-frame-pointer)
endif()

if(READER_SANITIZER_FLAGS)
    message(STATUS "Reader: sanitizer flags: ${READER_SANITIZER_FLAGS}")
    add_compile_options(${READER_SANITIZER_FLAGS})
    add_link_options(${READER_SANITIZER_FLAGS})
endif()

# ============================================
# Doxygen
# ============================================

if(READER_BUILD_DOCS)
    include(FetchContent)

    FetchContent_Declare(
        doxygen-awesome-css
        URL https://github.com/jothepro/doxygen-awesome-css/archive/refs/tags/v2.5.0.zip
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )

    FetchContent_MakeAvailable(doxygen-awesome-css)

    FetchContent_GetProperties(
        doxygen-awesome-css
        SOURCE_DIR AWESOME_CSS_DIR
    )

    find_package(Doxygen REQUIRED)

    find_program(DOT_EXECUTABLE dot)
    if(DOT_EXECUTABLE)
        set(READER_DOXYGEN_HAVE_DOT YES)
        message(STATUS "Reader: Doxygen graphs enabled (dot: ${DOT_EXECUTABLE})")
    else()
        set(READER_DOXYGEN_HAVE_DOT NO)
        message(STATUS "Reader: Graphviz dot not found; Doxygen graphs disabled")
    endif()

    set(DOXYFILE_IN
        ${CMAKE_CURRENT_SOURCE_DIR}/docs/Doxyfile.in
    )

    set(DOXYFILE_OUT
        ${CMAKE_CURRENT_BINARY_DIR}/Doxyfile
    )

    configure_file(
        ${DOXYFILE_IN}
        ${DOXYFILE_OUT}
        @ONLY
    )

    add_custom_target(docs
        COMMAND ${DOXYGEN_EXECUTABLE} ${DOXYFILE_OUT}
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        COMMENT "Generating Doxygen HTML documentation in ${CMAKE_CURRENT_BINARY_DIR}/docs/html"
        VERBATIM
    )
endif()

# ============================================
# Code Coverage
# ============================================

if(READER_ENABLE_COVERAGE)
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        message(FATAL_ERROR
            "Coverage currently supports GCC only"
        )
    endif()

    add_library(reader_coverage INTERFACE)

    target_compile_options(reader_coverage INTERFACE
        --coverage
        -O0
        -g
    )

    target_link_options(reader_coverage INTERFACE
        --coverage
    )

    message(STATUS "Reader: Code coverage enabled")
endif()

# ============================================
# Dependencies
# ============================================

find_package(spdlog REQUIRED)
find_package(SQLite3 REQUIRED)
find_package(ffmpeg REQUIRED)
find_package(ZLIB REQUIRED)
# find_package(Qt6 REQUIRED COMPONENTS
#     Core
#     Widgets
#     Multimedia
# )

# ============================================
# sqlite_modern_cpp
# ============================================

add_library(sqlite_modern_cpp INTERFACE)

target_include_directories(sqlite_modern_cpp
    SYSTEM INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}/external/sqlite_modern_cpp/hdr
)

# ============================================
# whisper.cpp
# ============================================

set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_SERVER OFF CACHE BOOL "" FORCE)

add_subdirectory(external/whisper.cpp)

# Treat whisper.cpp headers as system headers so compiler/clang-tidy
# diagnostics stay focused on project code.
function(reader_mark_include_system target)
    if(TARGET ${target})
        get_target_property(_include_dirs ${target} INTERFACE_INCLUDE_DIRECTORIES)
        if(_include_dirs)
            set_target_properties(${target} PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "")
            target_include_directories(${target} SYSTEM INTERFACE ${_include_dirs})
        endif()
    endif()
endfunction()

foreach(_whisper_target IN ITEMS whisper parakeet ggml ggml-base)
    reader_mark_include_system(${_whisper_target})
endforeach()

# ============================================
# Project
# ============================================

add_subdirectory(src)
add_subdirectory(tools)

# ============================================
# Tests
# ============================================

if(READER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
