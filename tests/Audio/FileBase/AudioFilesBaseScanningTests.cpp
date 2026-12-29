#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/AudioFilesBase.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

class AudioFilesBaseScanningTests : public AudioTestFixture {
  protected:
    void writeFile(const std::string& name, const std::string& content) {
        std::ofstream out(tempDir / name, std::ios::binary);
        ASSERT_TRUE(out.is_open());
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
    }

    static std::vector<std::string> relPaths(AudioFilesBase& af) {
        std::vector<std::string> out;
        for (const auto& fi : af.allFiles()) {
            out.push_back(fi.relPath);
        }
        return out;
    }
};

// -------- extension filtering --------

TEST_F(AudioFilesBaseScanningTests, IgnoresNonAudioExtensions) {
    createAudio("chapter.wav", 1.0);
    writeFile("readme.txt", "text");
    writeFile("cover.png", "png");
    writeFile("notes.md", "md");

    AudioFilesBase af(tempDir.string());
    af.prepare();

    EXPECT_EQ(af.fileCount(), 1);
    EXPECT_EQ(relPaths(af), std::vector<std::string>{"chapter.wav"});
}

TEST_F(AudioFilesBaseScanningTests, OnlyNonAudioIsEmptyBook) {
    writeFile("readme.txt", "text");
    writeFile("data.json", "{}");

    AudioFilesBase af(tempDir.string());
    af.prepare();
    EXPECT_EQ(af.fileCount(), 0);
    EXPECT_DOUBLE_EQ(af.totalSeconds(), 0.0);
}

TEST_F(AudioFilesBaseScanningTests, UppercaseExtensionIsAccepted) {
    // hasAudioExtension lowercases before comparing; a .WAV file must be
    // treated the same as .wav. The content is generated as .wav first and
    // then renamed so that the bytes are a valid WAV regardless of the
    // generator's extension handling.
    createAudio("chapter.wav", 1.0);
    std::filesystem::rename(tempDir / "chapter.wav", tempDir / "chapter.WAV");

    AudioFilesBase af(tempDir.string());
    af.prepare();
    EXPECT_EQ(af.fileCount(), 1);
    EXPECT_EQ(af.getFile(0).relPath, "chapter.WAV");
}

TEST_F(AudioFilesBaseScanningTests, CommonAudioExtensionsAreAccepted) {
    // The content is a real WAV in all three cases; only the extension
    // differs. This isolates the extension filter from the codec path.
    createAudio("chapter.wav", 1.0);
    std::filesystem::copy_file(tempDir / "chapter.wav", tempDir / "chapter.mp3");
    std::filesystem::copy_file(tempDir / "chapter.wav", tempDir / "chapter.flac");

    AudioFilesBase af(tempDir.string());
    af.prepare();
    EXPECT_EQ(af.fileCount(), 3);
}

// -------- recursion --------

TEST_F(AudioFilesBaseScanningTests, RecursesIntoSubdirectories) {
    std::filesystem::create_directories(tempDir / "subdir");
    createAudio("chapter.wav", 1.0);
    AudioTest::generateWav(tempDir / "subdir" / "bonus.wav", 0.5);

    AudioFilesBase af(tempDir.string());
    af.prepare();

    EXPECT_EQ(af.fileCount(), 2);
    auto paths = relPaths(af);
    EXPECT_NE(std::find(paths.begin(), paths.end(), "chapter.wav"), paths.end());
    EXPECT_NE(std::find(paths.begin(), paths.end(), "subdir/bonus.wav"), paths.end());
}

TEST_F(AudioFilesBaseScanningTests, SkipsBookCacheDirectory) {
    // Files placed inside .book_cache must never be picked up by the scan,
    // otherwise the cache directory would grow into an infinite feedback
    // loop once it contained any audio content.
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    ASSERT_EQ(af.fileCount(), 1);

    const auto cachePath = std::filesystem::path(af.cacheDir());
    AudioTest::generateWav(cachePath / "hidden.wav", 1.0);

    EXPECT_FALSE(af.refresh());
    EXPECT_EQ(af.fileCount(), 1);
}

// -------- natural sort --------

TEST_F(AudioFilesBaseScanningTests, NaturalSortOrdersDigitSuffixes) {
    // Lexicographic order would put "chapter10" before "chapter2";
    // natural order must place "chapter2" first.
    createAudio("chapter2.wav", 0.5);
    createAudio("chapter10.wav", 0.5);
    createAudio("chapter1.wav", 0.5);

    AudioFilesBase af(tempDir.string());
    af.prepare();

    const auto paths = relPaths(af);
    ASSERT_EQ(paths.size(), 3U);
    EXPECT_EQ(paths[0], "chapter1.wav");
    EXPECT_EQ(paths[1], "chapter2.wav");
    EXPECT_EQ(paths[2], "chapter10.wav");
}

TEST_F(AudioFilesBaseScanningTests, NaturalSortIsCaseInsensitive) {
    createAudio("B.wav", 0.5);
    createAudio("a.wav", 0.5);
    createAudio("C.wav", 0.5);

    AudioFilesBase af(tempDir.string());
    af.prepare();

    const auto paths = relPaths(af);
    ASSERT_EQ(paths.size(), 3U);
    EXPECT_EQ(paths[0], "a.wav");
    EXPECT_EQ(paths[1], "B.wav");
    EXPECT_EQ(paths[2], "C.wav");
}

TEST_F(AudioFilesBaseScanningTests, NaturalSortAcrossSubdirectories) {
    std::filesystem::create_directories(tempDir / "subdir");
    createAudio("book.wav", 0.5);
    AudioTest::generateWav(tempDir / "subdir" / "extra.wav", 0.5);

    AudioFilesBase af(tempDir.string());
    af.prepare();

    const auto paths = relPaths(af);
    ASSERT_EQ(paths.size(), 2U);
    EXPECT_EQ(paths[0], "book.wav");
    EXPECT_EQ(paths[1], "subdir/extra.wav");
}

// -------- index assignment --------

TEST_F(AudioFilesBaseScanningTests, IndicesAreContiguousAndOrdered) {
    for (int i = 1; i <= 5; ++i) {
        createAudio("chapter" + std::to_string(i) + ".wav", 0.1);
    }

    AudioFilesBase af(tempDir.string());
    af.prepare();

    const auto files = af.allFiles();
    ASSERT_EQ(files.size(), 5U);
    for (std::size_t i = 0; i < files.size(); ++i) {
        EXPECT_EQ(files[i].index, static_cast<int>(i));
    }
}

TEST_F(AudioFilesBaseScanningTests, TrailingDotExtensionIsRejected) {
    // "chapter.wav." has extension "." per std::filesystem, which is not in
    // the audio extension set. It must be filtered out.
    createAudio("chapter.wav", 1.0);
    std::filesystem::rename(tempDir / "chapter.wav", tempDir / "chapter.wav.");

    AudioFilesBase af(tempDir.string());
    af.prepare();
    EXPECT_EQ(af.fileCount(), 0);
}

TEST_F(AudioFilesBaseScanningTests, NoExtensionIsRejected) {
    createAudio("chapter.wav", 1.0);
    std::filesystem::rename(tempDir / "chapter.wav", tempDir / "chapter");

    AudioFilesBase af(tempDir.string());
    af.prepare();
    EXPECT_EQ(af.fileCount(), 0);
}

TEST_F(AudioFilesBaseScanningTests, RareSupportedExtensionsAreAccepted) {
    // .wv (WavPack) and .aiff are in the extension list. The content is a
    // valid WAV, which libavformat probes by content regardless of name.
    createAudio("chapter.wav", 1.0);
    std::filesystem::copy_file(tempDir / "chapter.wav", tempDir / "chapter.wv");
    std::filesystem::copy_file(tempDir / "chapter.wav", tempDir / "chapter.aiff");

    AudioFilesBase af(tempDir.string());
    af.prepare();
    EXPECT_EQ(af.fileCount(), 3);
}

TEST_F(AudioFilesBaseScanningTests, FilesWithSpacesInNameAreIndexed) {
    createAudio("my chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    ASSERT_EQ(af.fileCount(), 1);
    EXPECT_EQ(af.getFile(0).relPath, "my chapter.wav");
}

TEST_F(AudioFilesBaseScanningTests, FilesWithSpecialCharactersInNameAreIndexed) {
    createAudio("ch (1) [intro] - part.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    ASSERT_EQ(af.fileCount(), 1);
    EXPECT_EQ(af.getFile(0).relPath, "ch (1) [intro] - part.wav");
}

TEST_F(AudioFilesBaseScanningTests, NaturalSortHandlesLeadingZeros) {
    // "chapter01.wav" and "chapter1.wav" are equal under naturalCompare
    // (leading zeros are stripped). Both must end up indexed; the relative
    // order between them is unspecified but the two indices must be
    // distinct and contiguous.
    createAudio("chapter01.wav", 0.5);
    createAudio("chapter1.wav", 0.5);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    ASSERT_EQ(af.fileCount(), 2);
    EXPECT_NE(af.getFile(0).relPath, af.getFile(1).relPath);
    EXPECT_EQ(af.getFile(0).index, 0);
    EXPECT_EQ(af.getFile(1).index, 1);
}

TEST_F(AudioFilesBaseScanningTests, NaturalSortHandlesMultipleDigitGroups) {
    // "a1b2.wav" sorts before "a1b10.wav": the 2 vs 10 comparison wins.
    createAudio("a1b10.wav", 0.5);
    createAudio("a1b2.wav", 0.5);

    AudioFilesBase af(tempDir.string());
    af.prepare();

    ASSERT_EQ(af.fileCount(), 2);
    EXPECT_EQ(af.getFile(0).relPath, "a1b2.wav");
    EXPECT_EQ(af.getFile(1).relPath, "a1b10.wav");
}
