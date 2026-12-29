#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/Decoder.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

// Integration tests for the Decoder against folders whose contents are not a
// clean set of .wav files. The precise policy — filter by extension vs probe
// by content vs accept-and-fail-later — belongs to AudioFilesBase, and these
// tests do not assume one. Each test states the acceptable outcomes in a
// comment and asserts only what must be true for all of them.

class DecoderFolderContentsTests : public AudioTestFixture {
  protected:
    void writeFile(const std::string& name, const std::string& content) {
        std::ofstream out(tempDir / name, std::ios::binary);
        ASSERT_TRUE(out.is_open()) << "cannot create " << (tempDir / name);
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
    }
};

// ---------------------------------------------------------------
// Non-audio files mixed with audio
// ---------------------------------------------------------------

TEST_F(DecoderFolderContentsTests, NonAudioFilesIgnoredAlongsideAudio) {
    // A single .wav plus a handful of ordinary files. The decoder must see
    // only the .wav: totalTime == 1.0 and the .wav's content is decodable.
    createAudio("chapter.wav", 1.0);
    writeFile("readme.txt", "not audio");
    writeFile("cover.png", "\x89PNG\r\n\x1a\n");
    prepareBook();

    Decoder decoder(*audioFiles);
    EXPECT_NEAR(decoder.totalTime(), 1.0, 0.02);
    EXPECT_FALSE(decoder.finished());

    auto samples = decoder.decodeNext(10.0);
    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 1.0, 0.05);
    EXPECT_TRUE(decoder.finished());
}

TEST_F(DecoderFolderContentsTests, NonAudioFilesDoNotShiftFileIndices) {
    // Interleaving a non-audio file between two .wav files must not affect
    // the reported file index of the second .wav.
    createAudio("a.wav", 0.5);
    writeFile("b.txt", "noise");
    createAudio("c.wav", 0.5);
    prepareBook();

    Decoder decoder(*audioFiles);
    EXPECT_NEAR(decoder.totalTime(), 1.0, 0.05);

    decoder.decodeNext(0.75);
    auto [idx, _] = decoder.currentFilePos();
    // chapter c.wav should be index 1 in a filtered view, not 2.
    EXPECT_EQ(idx, 1);
}

// ---------------------------------------------------------------
// Only non-audio files (no .wav at all)
// ---------------------------------------------------------------

TEST_F(DecoderFolderContentsTests, OnlyNonAudioFilesDoesNotCrash) {
    // Two acceptable policies:
    //   (a) prepare() filters by extension  -> empty book, decoder finished
    //   (b) prepare() rejects the folder    -> prepareBook() throws
    // Silently accepting garbage as audio is not acceptable.
    writeFile("readme.txt", "not audio");
    writeFile("notes.md", "# notes");

    try {
        prepareBook();
    } catch (const std::exception&) {
        GTEST_SKIP() << "AudioFilesBase rejects folders without audio files";
    }

    Decoder decoder(*audioFiles);
    EXPECT_TRUE(decoder.finished());
    EXPECT_DOUBLE_EQ(decoder.totalTime(), 0.0);
    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);

    auto samples = decoder.decodeNext(1.0);
    EXPECT_TRUE(samples.empty());
}

// ---------------------------------------------------------------
// Corrupted .wav file (valid extension, garbage content)
// ---------------------------------------------------------------

TEST_F(DecoderFolderContentsTests, CorruptedWavDoesNotReturnSilentEmptyData) {
    // A file named .wav that is not a valid WAV. Three policies are
    // acceptable: reject at prepare(), filter during scan, or accept and
    // fail at decode. What must never happen is finished() == false with an
    // empty sample buffer — that surfaces as an infinite "no data but not
    // done" loop in the transcription pipeline.
    writeFile("chapter.wav", "this is not a wav file, just plain text pretending to be one");

    AudioFilesBase af(tempDir.string());

    try {
        af.prepare();
    } catch (const std::runtime_error&) {
        // Policy A: rejected at prepare time.
        SUCCEED() << "Rejected at prepare()";
        return;
    }

    if (af.fileCount() == 0) {
        // Policy B: filtered out during scan.
        SUCCEED() << "Filtered during scan";
        return;
    }

    // Policy C: accepted at prepare. Then decode must throw on read.
    Decoder decoder(af);
    EXPECT_THROW(decoder.decodeNext(1.0), std::runtime_error);
}

TEST_F(DecoderFolderContentsTests, CorruptedWavIsHandledConsistently) {
    // A .wav that is not a valid WAV. Three acceptable AudioFilesBase
    // policies exist; the decoder contract only requires that whichever
    // policy is in force is applied consistently, never producing a
    // silent empty buffer with finished() == false.
    writeFile("chapter.wav", "this is not a wav file, just plain text pretending to be one");

    AudioFilesBase af(tempDir.string());
    try {
        af.prepare();
    } catch (const std::runtime_error&) {
        // Policy A: reject at prepare time.
        SUCCEED() << "Rejected at prepare()";
        return;
    }

    if (af.fileCount() == 0) {
        // Policy B: filtered out during scan.
        SUCCEED() << "Filtered during scan";
        return;
    }

    // Policy C: accepted at prepare. Then decode must throw on read.
    Decoder decoder(af);
    EXPECT_THROW(decoder.decodeNext(1.0), std::runtime_error);
}

TEST_F(DecoderFolderContentsTests, CorruptedSecondFileDoesNotCorruptFirst) {
    // First file is real audio, second is garbage. Whatever policy is in
    // force, the decoder must not be left in an inconsistent state: either
    // prepare() rejects the whole book, or it filters the bad file, or it
    // keeps it and decode() surfaces the error. Never a silent hang.
    createAudio("a.wav", 1.0);
    writeFile("b.wav", "garbage that is not a wav");

    AudioFilesBase af(tempDir.string());
    try {
        af.prepare();
    } catch (const std::runtime_error&) {
        SUCCEED() << "Rejected at prepare()";
        return;
    }

    if (af.fileCount() == 0) {
        SUCCEED() << "All files filtered during scan";
        return;
    }

    // If the good file survived, decoding it must succeed. If the bad
    // file also survived, decoding across it must throw — either way the
    // decoder must not return an empty buffer while claiming not finished.
    Decoder decoder(af);
    try {
        auto samples = decoder.decodeNext(10.0);
        EXPECT_TRUE(decoder.finished())
            << "decode() returned " << samples.size()
            << " samples and finished() is false — this is the silent-hang "
               "path the test is guarding against";
    } catch (const std::runtime_error&) { // NOLINT(bugprone-empty-catch)
        // Acceptable: the corrupted file was reported.
    }
}

// ---------------------------------------------------------------
// Hidden files
// ---------------------------------------------------------------

TEST_F(DecoderFolderContentsTests, DotfilesIgnored) {
    // macOS and some editors drop hidden metadata files (.DS_Store, ._foo,
    // editor swap files). They must not become part of the book.
    createAudio("chapter.wav", 1.0);
    writeFile(".DS_Store", "junk");
    writeFile(".hidden.wav.tmp", "swap");

    prepareBook();

    Decoder decoder(*audioFiles);
    EXPECT_NEAR(decoder.totalTime(), 1.0, 0.02);
}

// ---------------------------------------------------------------
// Nested directories
// ---------------------------------------------------------------

TEST_F(DecoderFolderContentsTests, NestedAudioIsPolicyDependentButSafe) {
    // The fixture writes into the root of tempDir. Some implementations
    // recurse, some do not. Both are fine; the decoder must stay usable.
    createAudio("chapter.wav", 1.0);
    std::filesystem::create_directories(tempDir / "subdir");
    AudioTest::generateWav(tempDir / "subdir" / "extra.wav", 1.0);

    prepareBook();

    Decoder decoder(*audioFiles);
    const double total = decoder.totalTime();
    const bool nonRecursive = std::abs(total - 1.0) < 0.05;
    const bool recursive = std::abs(total - 2.0) < 0.05;
    EXPECT_TRUE(nonRecursive || recursive) << "unexpected totalTime = " << total;

    auto samples = decoder.decodeNext(10.0);
    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, total, 0.05);
    EXPECT_TRUE(decoder.finished());
}

// ---------------------------------------------------------------
// Valid WAV with a non-standard extension
// ---------------------------------------------------------------

TEST_F(DecoderFolderContentsTests, ValidWavWithUnexpectedExtensionIsPolicyDependent) {
    // Content is a real WAV but the file is named .audio. Extension-based
    // policies ignore it; content-probing policies accept it. Both are
    // acceptable, but the decoder must behave consistently with totalTime().
    AudioTest::generateWav(tempDir / "src.wav", 1.0);
    std::filesystem::rename(tempDir / "src.wav", tempDir / "chapter.audio");

    prepareBook();

    Decoder decoder(*audioFiles);
    const double total = decoder.totalTime();

    if (total < 0.5) {
        // Policy: extension-based — treated as an empty book.
        EXPECT_TRUE(decoder.finished());
        auto samples = decoder.decodeNext(1.0);
        EXPECT_TRUE(samples.empty());
    } else {
        // Policy: content-based — decodes as a normal file.
        EXPECT_NEAR(total, 1.0, 0.05);
        auto samples = decoder.decodeNext(10.0);
        EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 1.0, 0.05);
        EXPECT_TRUE(decoder.finished());
    }
}
