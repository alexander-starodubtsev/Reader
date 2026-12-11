cmake_minimum_required(VERSION 3.20)

project(Reader
    VERSION 1.0.0
    DESCRIPTION "Audio Reader"
    LANGUAGES CXX
)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# C++ standard
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Options
option(READER_BUILD_TESTS "Build tests" OFF)

include(FetchContent)


# ============================================
# Doxygen
# ============================================

option(READER_BUILD_DOCS "Build documentation" OFF)

if(READER_BUILD_DOCS)
    # ============================================
    # doxygen-awesome-css
    # ============================================

    FetchContent_Declare(
        doxygen-awesome-css
        URL https://github.com/jothepro/doxygen-awesome-css/archive/refs/tags/v2.5.0.zip
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )

    FetchContent_MakeAvailable(doxygen-awesome-css)

    # Get the downloaded source directory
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
# FFmpeg
# ============================================

find_package(PkgConfig REQUIRED)

pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET
    libavformat
    libavcodec
    libavutil
    libswresample
    libswscale
)

# ============================================
# spdlog
# ============================================

FetchContent_Declare(
    spdlog
    GIT_REPOSITORY https://github.com/gabime/spdlog.git
    GIT_TAG v1.15.3
)

FetchContent_MakeAvailable(spdlog)

# ============================================
# SQLite3
# ============================================

find_package(SQLite3 REQUIRED)

# ============================================
# sqlite_modern_cpp
# ============================================

FetchContent_Declare(
    sqlite_modern_cpp
    GIT_REPOSITORY https://github.com/SqliteModernCpp/sqlite_modern_cpp.git
    GIT_TAG master
    GIT_SHALLOW TRUE
)

FetchContent_MakeAvailable(sqlite_modern_cpp)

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
