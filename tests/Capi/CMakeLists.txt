add_executable(CapiTests
    ReaderCapiTests.cpp
)

target_link_libraries(CapiTests PRIVATE
    TestCommon
    reader_capi
    TestMain
    GTest::gtest
)

gtest_discover_tests(CapiTests)
