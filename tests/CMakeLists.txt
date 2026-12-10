include(FetchContent)

FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.zip
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)

FetchContent_MakeAvailable(googletest)

include(GoogleTest)

# Общие include-директории для тестов
add_library(TestCommon INTERFACE)

target_include_directories(TestCommon INTERFACE
    ${PROJECT_SOURCE_DIR}/include
    ${PROJECT_SOURCE_DIR}/tests
)

# Общий main для всех тестов
add_library(TestMain STATIC
    main.cpp
)

target_link_libraries(TestMain PUBLIC
    TestCommon
    GTest::gtest
    spdlog::spdlog
)

# Подключаем тестовые директории
add_subdirectory(Audio)
