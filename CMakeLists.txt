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
option(ENABLE_COVERAGE "Enable code coverage" OFF)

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
        COMMENT "Generating API documentation"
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
    INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}/external/sqlite_modern_cpp/hdr
)

# ============================================
# whisper.cpp
# ============================================

set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_SERVER OFF CACHE BOOL "" FORCE)

add_subdirectory(external/whisper.cpp)

# ============================================
# Project
# ============================================

add_subdirectory(src)

# ============================================
# Tests
# ============================================

if(READER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
