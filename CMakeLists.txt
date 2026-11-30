cmake_minimum_required(VERSION 3.15)
project(AudioBookTranscriber CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(SQLite3 REQUIRED)

# Build whisper.cpp and ggml
add_subdirectory(external/whisper.cpp)

add_executable(AudioBookTranscriber
    src/main.cpp
    src/AudioSource/AudioLibraryDatabase.cpp
    src/AudioSource/AudioSource.cpp
    src/AudioSource/AudioTranscriber.cpp
)

target_include_directories(AudioBookTranscriber PRIVATE
    include
)

target_link_libraries(AudioBookTranscriber PRIVATE
    SQLite::SQLite3
    whisper
)

if(MSVC)
    target_compile_options(AudioBookTranscriber PRIVATE /O2 /Oi /Gy)
else()
    target_compile_options(AudioBookTranscriber PRIVATE -O3 -march=native)
endif()
