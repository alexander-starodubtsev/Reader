add_executable(AudioTests
    Decoder/DecoderBasicTests.cpp
    Decoder/DecoderDecodeTests.cpp
    Decoder/DecoderEdgeCaseTests.cpp
    Decoder/DecoderMultiFileTests.cpp
    Decoder/DecoderSeekTests.cpp
)

target_link_libraries(AudioTests PRIVATE
    TestCommon
    reader_audio
    TestMain
    GTest::gtest
)

gtest_discover_tests(AudioTests)
