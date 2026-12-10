add_executable(Reader
    main.cpp
)

add_subdirectory(Audio)

target_include_directories(Reader PRIVATE
    ${PROJECT_SOURCE_DIR}/include
    #    ${sqlite_modern_cpp_SOURCE_DIR}/hdr
)

target_link_libraries(Reader PRIVATE
    spdlog::spdlog
    reader_audio
)
