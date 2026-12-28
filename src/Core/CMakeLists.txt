add_library(reader_core STATIC
    ../Audio/AudioFilesBase.cpp
    ../Audio/AudioTranscriber.cpp
    ../Audio/Decoder.cpp
    ../Storage/BookStore.cpp
    ../Text/TextNormalizer.cpp
    ../Text/TextImporter.cpp
    ../Text/TextStore.cpp
    ../Sync/SyncMap.cpp
    ../Sync/SyncStore.cpp
    ../Sync/Aligner.cpp
    ../Sync/SyncService.cpp
    ../Sync/SentenceIndex.cpp
)

target_include_directories(reader_core
    PUBLIC
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(reader_core
    PUBLIC
        ffmpeg::ffmpeg
        SQLite::SQLite3
        whisper
        spdlog::spdlog
        sqlite_modern_cpp
    PRIVATE
        ZLIB::ZLIB
)

if(READER_ENABLE_COVERAGE)
    target_link_libraries(reader_core PRIVATE reader_coverage)
endif()
