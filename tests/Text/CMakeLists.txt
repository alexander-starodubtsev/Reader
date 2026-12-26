add_executable(TextTests
    TextNormalizerTests.cpp
    TextImportSearchTests.cpp
)

target_link_libraries(TextTests PRIVATE
    TestCommon
    reader_core
    TestMain
    GTest::gtest
)

gtest_discover_tests(TextTests)
