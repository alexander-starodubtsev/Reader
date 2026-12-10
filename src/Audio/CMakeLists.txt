add_library(reader_audio STATIC
    AudioFilesBase.cpp
    AudioTranscriber.cpp
    Decoder.cpp
)

target_include_directories(reader_audio
    PUBLIC
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(reader_audio
    PUBLIC
        PkgConfig::FFMPEG
        SQLite3::SQLite3
        whisper
        spdlog::spdlog

)

target_include_directories(reader_audio PRIVATE
    ${sqlite_modern_cpp_SOURCE_DIR}/hdr
)
