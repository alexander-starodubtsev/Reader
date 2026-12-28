add_executable(AppTests
    BookSessionTests.cpp
    JobSchedulerTests.cpp
    LibraryServiceTests.cpp
    PlaybackControllerTests.cpp
    SyncOrchestratorTests.cpp
    SyncPipelineTests.cpp
)

target_link_libraries(AppTests PRIVATE
    TestCommon
    reader_app
    reader_core
    TestMain
    GTest::gtest
)

gtest_discover_tests(AppTests)
