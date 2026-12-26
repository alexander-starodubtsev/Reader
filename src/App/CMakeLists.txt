add_library(reader_app STATIC
    BookSession.cpp
    JobScheduler.cpp
    LibraryService.cpp
    PlaybackController.cpp
    SyncPipeline.cpp
    Transcriber.cpp
)

target_include_directories(reader_app
    PUBLIC
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(reader_app
    PUBLIC
        reader_audio
)

if(READER_ENABLE_COVERAGE)
    target_link_libraries(reader_app PRIVATE reader_coverage)
endif()
