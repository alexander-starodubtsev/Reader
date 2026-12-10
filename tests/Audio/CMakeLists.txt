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

    FileBase/AudioFilesBaseConstructionTests.cpp
    FileBase/AudioFilesBaseLifecycleTests.cpp
    FileBase/AudioFilesBaseMetadataTests.cpp
    FileBase/AudioFilesBaseRefreshTests.cpp
    FileBase/AudioFilesBaseErrorHandlingTests.cpp
    FileBase/AudioFilesBaseLocateByTimeTests.cpp
    FileBase/AudioFilesBasePrepareTests.cpp
    FileBase/AudioFilesBaseScanningTests.cpp
    FileBase/AudioFilesBaseFieldVerificationTests.cpp
    FileBase/AudioFilesBaseMetadataEdgeTests.cpp
    FileBase/AudioFilesBaseQueryTests.cpp
    FileBase/AudioFilesBasePersistenceWorkflowTests.cpp
)

target_link_libraries(AudioTests PRIVATE
    TestCommon
    reader_audio
    TestMain
    GTest::gtest
)

gtest_discover_tests(AudioTests)
