add_library(reader_audio STATIC
    AudioDecoder.cpp
    AudioLibraryDatabase.cpp
    AudioSegmentTranscriber.cpp
    AudioTranscriber.cpp
)

target_include_directories(reader_audio
    PUBLIC
        ${PROJECT_SOURCE_DIR}/include
    PRIVATE
        "${sqlite_modern_cpp_SOURCE_DIR}/hdr"
)

target_link_libraries(reader_audio
    PUBLIC
        SQLite::SQLite3
        whisper
        PkgConfig::FFMPEG
)

target_compile_features(reader_audio PUBLIC cxx_std_17)

target_compile_definitions(reader_audio
    PUBLIC WHISPER_MODEL_PATH="${WHISPER_MODEL_PATH}"
)

if(MSVC)
    target_compile_options(reader_audio PRIVATE /W4)
else()
    target_compile_options(reader_audio PRIVATE -Wall -Wextra -Wpedantic)
endif()
