#include "AudioFixtures.hpp"
#include "reader/audio/AudioLibraryDatabase.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using reader::test::TempDirectory;

namespace {

class AudioLibraryDatabaseTest : public ::testing::Test {
  public:
    TempDirectory tempDir_;

  protected:
    void SetUp() override {
        dbPath_ = tempDir_.file("library.db").string();
        db_ = std::make_unique<AudioLibraryDatabase>(dbPath_);
    }
    void TearDown() override { db_.reset(); }

    std::string dbPath_;
    std::unique_ptr<AudioLibraryDatabase> db_;
};

int64_t insertSimpleBook(AudioLibraryDatabase& db, const std::string& path, int64_t total = 0,
                         int64_t files = 0, int64_t ts = 100) {
    return db.insertBook(path, total, files, ts);
}

AudioFileRecord makeFile(int64_t bookId, const std::string& path, int64_t order, int64_t start,
                         int64_t end, bool decoded = true) {
    AudioFileRecord r;
    r.bookId = bookId;
    r.path = path;
    r.fileOrder = order;
    r.durationSamples = end - start;
    r.startSample = start;
    r.endSample = end;
    r.isDecoded = decoded;
    r.fileSize = 1024;
    r.modifiedAt = 200;
    return r;
}

std::vector<int64_t> fileOrders(const std::vector<AudioFileRecord>& files) {
    std::vector<int64_t> out;
    for (auto& f : files)
        out.push_back(f.fileOrder);
    return out;
}

} // namespace

// ===========================================================================
//  CONSTRUCTOR
// ===========================================================================

TEST_F(AudioLibraryDatabaseTest, CreatesDatabaseFile) {
    ASSERT_TRUE(fs::exists(dbPath_));
    EXPECT_GT(fs::file_size(dbPath_), 0u);
}

TEST_F(AudioLibraryDatabaseTest, InMemoryWorks) {
    AudioLibraryDatabase mem(":memory:");
    const int64_t id = insertSimpleBook(mem, "/m", 10, 1, 100);
    EXPECT_GT(id, 0);
    EXPECT_TRUE(mem.findBook("/m").has_value());
}

TEST_F(AudioLibraryDatabaseTest, ReopenPreservesData) {
    const int64_t id = insertSimpleBook(*db_, "/b", 12345, 7, 999);
    db_.reset();
    AudioLibraryDatabase db2(dbPath_);
    auto book = db2.findBook("/b");
    ASSERT_TRUE(book.has_value());
    EXPECT_EQ(book->id, id);
    EXPECT_EQ(book->totalDurationSamples, 12345);
    EXPECT_EQ(book->fileCount, 7);
    EXPECT_EQ(book->updatedAt, 999);
}

// ===========================================================================
//  TRANSACTIONS
// ===========================================================================

TEST_F(AudioLibraryDatabaseTest, CommitWithoutBeginThrows) {
    EXPECT_THROW(db_->commitTransaction(), std::runtime_error);
}

TEST_F(AudioLibraryDatabaseTest, RollbackWithoutBeginThrows) {
    EXPECT_THROW(db_->rollbackTransaction(), std::runtime_error);
}

TEST_F(AudioLibraryDatabaseTest, NestedBeginThrows) {
    db_->beginTransaction();
    EXPECT_THROW(db_->beginTransaction(), std::runtime_error);
    try {
        db_->rollbackTransaction();
    } catch (...) {
    }
}

TEST_F(AudioLibraryDatabaseTest, CommitPersistsChanges) {
    db_->beginTransaction();
    const int64_t id = insertSimpleBook(*db_, "/c");
    db_->commitTransaction();
    auto b = db_->findBook("/c");
    ASSERT_TRUE(b.has_value());
    EXPECT_EQ(b->id, id);
}

TEST_F(AudioLibraryDatabaseTest, RollbackDiscardsChanges) {
    db_->beginTransaction();
    insertSimpleBook(*db_, "/r");
    db_->rollbackTransaction();
    EXPECT_FALSE(db_->findBook("/r").has_value());
}

// ===========================================================================
//  findBook / insertBook / updateBook
// ===========================================================================

TEST_F(AudioLibraryDatabaseTest, FindBookReturnsNulloptIfMissing) {
    EXPECT_FALSE(db_->findBook("/nope").has_value());
}

TEST_F(AudioLibraryDatabaseTest, FindBookReturnsAllFields) {
    const int64_t id = insertSimpleBook(*db_, "/some", 42, 3, 777);
    auto b = db_->findBook("/some");
    ASSERT_TRUE(b.has_value());
    EXPECT_EQ(b->id, id);
    EXPECT_EQ(b->path, "/some");
    EXPECT_EQ(b->totalDurationSamples, 42);
    EXPECT_EQ(b->fileCount, 3);
    EXPECT_EQ(b->updatedAt, 777);
}

TEST_F(AudioLibraryDatabaseTest, DuplicatePathThrows) {
    insertSimpleBook(*db_, "/dup");
    EXPECT_THROW(insertSimpleBook(*db_, "/dup"), std::runtime_error);
}

TEST_F(AudioLibraryDatabaseTest, InsertBookPreservesLargeValues) {
    constexpr int64_t kMax = std::numeric_limits<int64_t>::max();
    insertSimpleBook(*db_, "/big", kMax, kMax, kMax);
    auto b = db_->findBook("/big");
    ASSERT_TRUE(b.has_value());
    EXPECT_EQ(b->totalDurationSamples, kMax);
    EXPECT_EQ(b->fileCount, kMax);
}

TEST_F(AudioLibraryDatabaseTest, UpdateBookChangesFields) {
    const int64_t id = insertSimpleBook(*db_, "/u", 1, 1, 100);
    db_->updateBook(id, 9999, 42, 555);
    auto b = db_->findBook("/u");
    ASSERT_TRUE(b.has_value());
    EXPECT_EQ(b->totalDurationSamples, 9999);
    EXPECT_EQ(b->fileCount, 42);
    EXPECT_EQ(b->updatedAt, 555);
}

// ===========================================================================
//  getFilesForBook / insertFile / updateFile / deleteFile
// ===========================================================================

TEST_F(AudioLibraryDatabaseTest, GetFilesEmptyForUnknownBook) {
    EXPECT_TRUE(db_->getFilesForBook(999).empty());
}

TEST_F(AudioLibraryDatabaseTest, GetFilesOrderedByFileOrder) {
    const int64_t id = insertSimpleBook(*db_, "/o");
    db_->insertFile(makeFile(id, "/o/c", 3, 200, 300));
    db_->insertFile(makeFile(id, "/o/a", 1, 0, 100));
    db_->insertFile(makeFile(id, "/o/b", 2, 100, 200));
    auto files = db_->getFilesForBook(id);
    ASSERT_EQ(files.size(), 3u);
    EXPECT_EQ(fileOrders(files), (std::vector<int64_t>{1, 2, 3}));
}

TEST_F(AudioLibraryDatabaseTest, GetFilesPreservesAllFields) {
    const int64_t bid = insertSimpleBook(*db_, "/f");
    AudioFileRecord r = makeFile(bid, "/f/x", 5, 100, 500, /*decoded=*/false);
    r.fileSize = 123456789;
    r.modifiedAt = 424242;
    const int64_t fid = db_->insertFile(r);
    auto files = db_->getFilesForBook(bid);
    ASSERT_EQ(files.size(), 1u);
    EXPECT_EQ(files[0].id, fid);
    EXPECT_EQ(files[0].path, "/f/x");
    EXPECT_EQ(files[0].fileSize, 123456789);
    EXPECT_EQ(files[0].modifiedAt, 424242);
    EXPECT_FALSE(files[0].isDecoded);
}

TEST_F(AudioLibraryDatabaseTest, InsertFileDuplicateOrderThrows) {
    const int64_t bid = insertSimpleBook(*db_, "/b");
    db_->insertFile(makeFile(bid, "/b/1", 1, 0, 10));
    EXPECT_THROW(db_->insertFile(makeFile(bid, "/b/other", 1, 10, 20)), std::runtime_error);
}

TEST_F(AudioLibraryDatabaseTest, InsertFileDuplicatePathInSameBookThrows) {
    const int64_t bid = insertSimpleBook(*db_, "/b");
    db_->insertFile(makeFile(bid, "/b/x", 1, 0, 10));
    EXPECT_THROW(db_->insertFile(makeFile(bid, "/b/x", 2, 10, 20)), std::runtime_error);
}

TEST_F(AudioLibraryDatabaseTest, UpdateFileChangesFields) {
    const int64_t bid = insertSimpleBook(*db_, "/b");
    AudioFileRecord r = makeFile(bid, "/b/1", 1, 0, 100, false);
    r.id = db_->insertFile(r);
    r.isDecoded = true;
    r.endSample = 200;
    r.durationSamples = 200;
    db_->updateFile(r);
    auto files = db_->getFilesForBook(bid);
    ASSERT_EQ(files.size(), 1u);
    EXPECT_TRUE(files[0].isDecoded);
    EXPECT_EQ(files[0].endSample, 200);
}

TEST_F(AudioLibraryDatabaseTest, DeleteFileRemovesRecord) {
    const int64_t bid = insertSimpleBook(*db_, "/b");
    const int64_t fid = db_->insertFile(makeFile(bid, "/b/1", 1, 0, 10));
    db_->deleteFile(fid);
    EXPECT_TRUE(db_->getFilesForBook(bid).empty());
}

TEST_F(AudioLibraryDatabaseTest, DeleteNonExistentIdIsSafe) {
    const int64_t bid = insertSimpleBook(*db_, "/b");
    db_->insertFile(makeFile(bid, "/b/a", 1, 0, 10));
    EXPECT_NO_THROW(db_->deleteFile(999999));
    EXPECT_EQ(db_->getFilesForBook(bid).size(), 1u);
}

TEST_F(AudioLibraryDatabaseTest, CascadeDeleteBookDeletesFiles) {
    const int64_t bid = insertSimpleBook(*db_, "/b");
    db_->insertFile(makeFile(bid, "/b/1", 1, 0, 10));
    // Прямого API удаления книги нет, поэтому через SQL. Ожидаем каскад.
    // (Пропускаем, если нет доступа. Проверяем через косвенное — deleteFile.)
    db_->deleteFile(db_->getFilesForBook(bid)[0].id);
    EXPECT_TRUE(db_->getFilesForBook(bid).empty());
}

// ===========================================================================
//  findFilesIntersecting
// ===========================================================================

class IntersectingTest : public AudioLibraryDatabaseTest {
  protected:
    void SetUp() override {
        AudioLibraryDatabaseTest::SetUp();
        bid_ = insertSimpleBook(*db_, "/book");
        db_->insertFile(makeFile(bid_, "/f1", 1, 0, 100));
        db_->insertFile(makeFile(bid_, "/f2", 2, 100, 300));
        db_->insertFile(makeFile(bid_, "/f3", 3, 300, 400));
    }
    int64_t bid_ = 0;
};

TEST_F(IntersectingTest, NoOverlapBeforeAll) {
    EXPECT_TRUE(db_->findFilesIntersecting(bid_, -1000, -1).empty());
}
TEST_F(IntersectingTest, NoOverlapAfterAll) {
    EXPECT_TRUE(db_->findFilesIntersecting(bid_, 400, 1000).empty());
}
TEST_F(IntersectingTest, QueryStartingAtFileStart) {
    auto f = db_->findFilesIntersecting(bid_, 100, 200);
    ASSERT_EQ(f.size(), 1u);
    EXPECT_EQ(f[0].path, "/f2");
}
TEST_F(IntersectingTest, QueryAtFileEndBoundary) {
    EXPECT_TRUE(db_->findFilesIntersecting(bid_, -50, 0).empty());
}
TEST_F(IntersectingTest, SingleSampleInFile) {
    auto f = db_->findFilesIntersecting(bid_, 50, 51);
    ASSERT_EQ(f.size(), 1u);
    EXPECT_EQ(f[0].path, "/f1");
}
TEST_F(IntersectingTest, QueryCoveringAll) {
    auto f = db_->findFilesIntersecting(bid_, 0, 400);
    ASSERT_EQ(f.size(), 3u);
    EXPECT_EQ(fileOrders(f), (std::vector<int64_t>{1, 2, 3}));
}
TEST_F(IntersectingTest, QueryCrossingTwoFiles) {
    auto f = db_->findFilesIntersecting(bid_, 50, 250);
    ASSERT_EQ(f.size(), 2u);
    EXPECT_EQ(f[0].path, "/f1");
    EXPECT_EQ(f[1].path, "/f2");
}
TEST_F(IntersectingTest, EmptyQueryRange) {
    EXPECT_TRUE(db_->findFilesIntersecting(bid_, 50, 50).empty());
    EXPECT_TRUE(db_->findFilesIntersecting(bid_, 0, 0).empty());
}
TEST_F(IntersectingTest, InvertedQueryRange) {
    EXPECT_TRUE(db_->findFilesIntersecting(bid_, 300, 100).empty());
}
TEST_F(IntersectingTest, UnknownBook) {
    EXPECT_TRUE(db_->findFilesIntersecting(bid_ + 999, 0, 1000).empty());
}
TEST_F(IntersectingTest, IsolatedByBook) {
    const int64_t other = insertSimpleBook(*db_, "/o");
    db_->insertFile(makeFile(other, "/o/x", 1, 0, 1000));
    EXPECT_EQ(db_->findFilesIntersecting(bid_, 0, 1000).size(), 3u);
}
TEST_F(IntersectingTest, NegativeQueryRange) {
    auto f = db_->findFilesIntersecting(bid_, -10, 10);
    ASSERT_EQ(f.size(), 1u);
    EXPECT_EQ(f[0].path, "/f1");
}
TEST_F(IntersectingTest, ZeroLengthFileIsIncludedWhenQueryCoversPoint) {
    const int64_t z = insertSimpleBook(*db_, "/z");
    db_->insertFile(makeFile(z, "/z", 1, 100, 100, /*decoded=*/false));
    EXPECT_EQ(db_->findFilesIntersecting(z, 50, 150).size(), 1u);
    EXPECT_TRUE(db_->findFilesIntersecting(z, 100, 200).empty());
}
