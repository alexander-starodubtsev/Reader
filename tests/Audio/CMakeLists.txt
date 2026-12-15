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


# ---------------------------------------------------------------------------
# 2) TranscriberTests — a separate binary, WITHOUT reader_audio and WITHOUT whisper
# ---------------------------------------------------------------------------
add_executable(TranscriberTests
    Transcriber/AudioTranscriberTests.cpp
    Transcriber/mock_whisper.cpp
    ${CMAKE_SOURCE_DIR}/src/Audio/AudioTranscriber.cpp
)

target_include_directories(TranscriberTests PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/external/whisper.cpp/include
    ${CMAKE_SOURCE_DIR}/external/whisper.cpp/ggml/include
    ${CMAKE_CURRENT_SOURCE_DIR}/Transcriber
)

target_link_libraries(TranscriberTests PRIVATE
    TestCommon
    TestMain
    GTest::gtest
)

gtest_discover_tests(TranscriberTests)
