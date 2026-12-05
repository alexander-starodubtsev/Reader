cmake_minimum_required(VERSION 3.15)

project(AudioBookTranscriber LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# --------------------------------------------------
# Dependencies
# --------------------------------------------------

find_package(SQLite3 REQUIRED)
find_package(PkgConfig REQUIRED)

pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET
    libavformat
    libavcodec
    libswresample
    libavutil
)

# --------------------------------------------------
# sqlite_modern_cpp (header-only)
# --------------------------------------------------

include(FetchContent)

FetchContent_Declare(
    sqlite_modern_cpp
    GIT_REPOSITORY https://github.com/SqliteModernCpp/sqlite_modern_cpp.git
    GIT_TAG        v3.2
)

FetchContent_MakeAvailable(sqlite_modern_cpp)

# --------------------------------------------------
# Whisper.cpp
# --------------------------------------------------

add_subdirectory(external/whisper.cpp)

# --------------------------------------------------
# Whisper model configuration
# --------------------------------------------------

set(WHISPER_MODEL "ggml-tiny.bin" CACHE STRING
    "Whisper model filename"
)

set(WHISPER_MODEL_PATH
    "${CMAKE_SOURCE_DIR}/external/whisper.cpp/models/${WHISPER_MODEL}"
)

if(NOT EXISTS "${WHISPER_MODEL_PATH}")
    message(FATAL_ERROR
        "Whisper model not found: ${WHISPER_MODEL_PATH}"
    )
endif()

message(STATUS "Whisper model: ${WHISPER_MODEL_PATH}")

# --------------------------------------------------
# Application
# --------------------------------------------------

add_executable(AudioBookTranscriber
    src/main.cpp
    src/AudioSource/AudioLibraryDatabase.cpp
    src/AudioSource/AudioSegmentTranscriber.cpp
    src/AudioSource/AudioDecoder.cpp
    # src/AudioSource/AudioSource.cpp
    src/AudioSource/AudioTranscriber.cpp
)

target_include_directories(AudioBookTranscriber PRIVATE
    include
    "${sqlite_modern_cpp_SOURCE_DIR}/hdr"
)

target_link_libraries(AudioBookTranscriber PRIVATE
    SQLite::SQLite3
    whisper
    PkgConfig::FFMPEG
)

# --------------------------------------------------
# Compile definitions
# --------------------------------------------------

target_compile_definitions(AudioBookTranscriber PRIVATE
    WHISPER_MODEL_PATH="${WHISPER_MODEL_PATH}"
)

# --------------------------------------------------
# Compiler optimizations
# --------------------------------------------------

if(MSVC)
    target_compile_options(AudioBookTranscriber PRIVATE
        /O2 /Oi /Gy
    )
else()
    target_compile_options(AudioBookTranscriber PRIVATE
        -O3 -march=native
    )
endif()
