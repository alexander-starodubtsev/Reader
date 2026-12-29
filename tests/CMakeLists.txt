include(FetchContent)

FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.zip
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)

FetchContent_MakeAvailable(googletest)

include(GoogleTest)

# Common include directories for tests
add_library(TestCommon INTERFACE)

target_include_directories(TestCommon INTERFACE
    ${PROJECT_SOURCE_DIR}/include
    ${PROJECT_SOURCE_DIR}/tests
)

# Common main for all tests
add_library(TestMain STATIC
    main.cpp
)

target_link_libraries(TestMain PUBLIC
    TestCommon
    GTest::gtest
    spdlog::spdlog
)

# Include test directories
add_subdirectory(Storage)
add_subdirectory(Text)
add_subdirectory(Sync)
add_subdirectory(App)
add_subdirectory(Capi)
add_subdirectory(Audio)
