add_executable(StorageTests
    BookStoreTests.cpp
)

target_link_libraries(StorageTests PRIVATE
    TestCommon
    reader_audio
    TestMain
    GTest::gtest
)

gtest_discover_tests(StorageTests)
