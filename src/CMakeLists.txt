add_executable(Reader
    main.cpp
)

add_subdirectory(Core)
add_subdirectory(App)
add_subdirectory(Capi)

target_include_directories(Reader PRIVATE
    ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(Reader PRIVATE
    spdlog::spdlog
    reader_core
    reader_app
)
