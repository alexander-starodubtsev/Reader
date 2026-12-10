add_executable(AudioTests
    Decoder/DecoderBasicTests.cpp
    Decoder/DecoderDecodeTests.cpp
    Decoder/DecoderEdgeCaseTests.cpp
    Decoder/DecoderMultiFileTests.cpp
    Decoder/DecoderSampleRateTests.cpp
    Decoder/DecoderConstructorTests.cpp
    Decoder/DecoderDeterminismTests.cpp
    Decoder/DecoderEmptyBookTests.cpp
    Decoder/DecoderSafetyTests.cpp
    Decoder/DecoderSeekTests.cpp
    Decoder/DecoderFolderContentsTests.cpp
)

target_link_libraries(AudioTests PRIVATE
    TestCommon
    reader_audio
    TestMain
    GTest::gtest
)

gtest_discover_tests(AudioTests)
