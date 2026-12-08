add_library(reader_logging STATIC
    logging.cpp
)

target_include_directories(reader_logging
    PUBLIC
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(reader_logging
    PUBLIC
        spdlog::spdlog
)
