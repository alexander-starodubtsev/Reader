#include "Common/BookStoreTestFixture.hpp"

#include "reader/App/LibraryService.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

class LibraryServiceTest : public BookStoreTestFixture {
  protected:
    void SetUp() override {
        BookStoreTestFixture::SetUp();
        dbPath = (tempDir / "library" / "library.db").string();
        bookOne = tempDir / "book-one";
        bookTwo = tempDir / "book-two";
        fs::create_directories(bookOne);
        fs::create_directories(bookTwo);
    }

    std::string dbPath;
    fs::path bookOne;
    fs::path bookTwo;
};

TEST_F(LibraryServiceTest, AddsListsUpdatesAndPersistsBooks) {
    int64_t firstId = 0;
    {
        LibraryService library(dbPath);
        library.prepare();
        EXPECT_EQ(library.schemaVersion(), 1);
        EXPECT_TRUE(library.listBooks().empty());
        EXPECT_FALSE(library.book(42).has_value());

        const auto book = library.addBook(bookOne.string());
        firstId = book.id;
        EXPECT_GT(book.id, 0);
        EXPECT_EQ(book.title, "book-one");
        EXPECT_EQ(book.bookDir, fs::weakly_canonical(bookOne).string());
        EXPECT_GT(book.addedAt, 0);
        EXPECT_EQ(book.lastOpenedAt, 0);

        // Adding the same directory updates metadata instead of duplicating.
        const auto updated = library.addBook(bookOne.string(), "First Book", "Author A");
        EXPECT_EQ(updated.id, book.id);
        EXPECT_EQ(updated.title, "First Book");
        EXPECT_EQ(updated.author, "Author A");
        EXPECT_EQ(library.listBooks().size(), 1U);

        const auto second = library.addBook(bookTwo.string(), "Second Book");
        EXPECT_NE(second.id, book.id);

        library.touchOpened(book.id);
        const auto listed = library.listBooks();
        ASSERT_EQ(listed.size(), 2U);
        EXPECT_EQ(listed[0].id, book.id);
        EXPECT_EQ(listed[1].id, second.id);

        EXPECT_TRUE(library.updateMetadata(second.id, "Renamed", "Author B"));
        EXPECT_FALSE(library.updateMetadata(999, "x", "y"));
        const auto renamed = library.book(second.id);
        ASSERT_TRUE(renamed.has_value());
        EXPECT_EQ(renamed.value().title, "Renamed");
        EXPECT_EQ(renamed.value().author, "Author B");
    }

    // Data survives reopening the registry database.
    LibraryService reopened(dbPath);
    reopened.prepare();
    const auto books = reopened.listBooks();
    ASSERT_EQ(books.size(), 2U);
    EXPECT_EQ(books[0].id, firstId);

    // Migrations are idempotent.
    reopened.prepare();
    EXPECT_EQ(reopened.listBooks().size(), 2U);
}

TEST_F(LibraryServiceTest, AssociatesTextSourceAndRemovesBooks) {
    LibraryService library(dbPath);
    library.prepare();

    const auto book = library.addBook(bookOne.string());
    ASSERT_GT(book.id, 0);

    // Text file relative to the book directory is resolved against it.
    {
        std::ofstream out(bookOne / "story.epub");
        out << "placeholder";
    }
    EXPECT_TRUE(library.setTextSource(book.id, "story.epub"));
    auto withText = library.book(book.id);
    ASSERT_TRUE(withText.has_value());
    EXPECT_EQ(withText.value().textFormat, "epub");
    EXPECT_EQ(withText.value().textPath, fs::weakly_canonical(bookOne / "story.epub").string());

    EXPECT_TRUE(library.setTextSource(book.id, (bookOne / "story.txt").string(), "fb2"));
    withText = library.book(book.id);
    ASSERT_TRUE(withText.has_value());
    EXPECT_EQ(withText.value().textFormat, "fb2");
    EXPECT_FALSE(library.setTextSource(999, "story.txt"));
    EXPECT_FALSE(library.setTextSource(book.id, ""));

    EXPECT_TRUE(library.removeBook(book.id));
    EXPECT_FALSE(library.removeBook(book.id));
    EXPECT_TRUE(library.listBooks().empty());
}

TEST_F(LibraryServiceTest, RejectsInvalidInputs) {
    LibraryService library(dbPath);
    EXPECT_THROW(library.addBook(bookOne.string()), std::runtime_error);

    library.prepare();
    EXPECT_THROW(library.addBook(""), std::runtime_error);
    EXPECT_THROW(library.addBook((tempDir / "missing").string()), std::runtime_error);
    EXPECT_THROW(LibraryService(""), std::runtime_error);

    LibraryService other(dbPath);
    other.prepare();
    const auto book = other.addBook(bookOne.string());
    EXPECT_TRUE(other.findByDir(bookOne.string()).has_value());
    EXPECT_FALSE(other.findByDir(bookTwo.string()).has_value());
}
