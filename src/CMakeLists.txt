add_subdirectory(Audio)
add_subdirectory(Logging)

add_executable(Reader
    main.cpp
)

target_include_directories(Reader PRIVATE
    ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(Reader PRIVATE
    spdlog::spdlog
    reader_audio
    reader_logging
    SQLite3::SQLite3
)

target_include_directories(Reader PRIVATE
    ${sqlite_modern_cpp_SOURCE_DIR}/hdr
)
