add_executable(reader_demo
    demo/main.cpp
)

target_include_directories(reader_demo PRIVATE
    ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(reader_demo PRIVATE
    spdlog::spdlog
    reader_core
    reader_app
)
