#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/AudioFilesBase.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <stdexcept>
#include <string>

class AudioFilesBaseConstructionTests : public AudioTestFixture {};

TEST_F(AudioFilesBaseConstructionTests, RejectsEmptyBookDir) {
    EXPECT_THROW(AudioFilesBase{""}, std::runtime_error);
}

TEST_F(AudioFilesBaseConstructionTests, BookDirIsAbsolute) {
    AudioFilesBase af(tempDir.string());
    EXPECT_TRUE(std::filesystem::path(af.bookDir()).is_absolute());
}

TEST_F(AudioFilesBaseConstructionTests, BookDirMatchesNormalizedTempDir) {
    AudioFilesBase af(tempDir.string());
    const std::filesystem::path expected = std::filesystem::absolute(tempDir).lexically_normal();
    EXPECT_EQ(af.bookDir(), expected.string());
}

TEST_F(AudioFilesBaseConstructionTests, CacheDirIsBookDirDotBookCache) {
    AudioFilesBase af(tempDir.string());
    const std::filesystem::path bookPath(af.bookDir());
    const std::filesystem::path cachePath(af.cacheDir());
    EXPECT_EQ(cachePath.parent_path(), bookPath);
    EXPECT_EQ(cachePath.filename(), ".book_cache");
}

TEST_F(AudioFilesBaseConstructionTests, ConstructorDoesNotCreateCacheDir) {
    // Cache directory creation is the responsibility of prepare(); the
    // constructor must be side-effect-free with respect to the filesystem.
    AudioFilesBase af(tempDir.string());
    EXPECT_FALSE(std::filesystem::exists(af.cacheDir()));
}

TEST_F(AudioFilesBaseConstructionTests, NonExistentDirDoesNotThrowOnConstruction) {
    // fs::absolute does not require the path to exist. Validation is deferred
    // to prepare().
    const auto missing = tempDir / "does_not_exist";
    EXPECT_NO_THROW(AudioFilesBase af(missing.string()));
}

TEST_F(AudioFilesBaseConstructionTests, RelativePathIsNormalizedToAbsolute) {
    // "/. /" segments and trailing separators must not survive normalization.
    AudioFilesBase af(tempDir.string() + "/./");
    EXPECT_EQ(af.bookDir().find("/./"), std::string::npos);
    EXPECT_FALSE(af.bookDir().empty());
    EXPECT_NE(af.bookDir().back(), '/');
}
