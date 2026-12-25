add_executable(SyncTests
    AlignerSyncMapTests.cpp
    SyncStoreServiceTests.cpp
)

target_link_libraries(SyncTests PRIVATE
    TestCommon
    reader_audio
    TestMain
    GTest::gtest
)

gtest_discover_tests(SyncTests)
