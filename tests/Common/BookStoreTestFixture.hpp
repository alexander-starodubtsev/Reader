#pragma once

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <string>

/// Shared temp book directory fixture for text/sync/storage tests.
class BookStoreTestFixture : public ::testing::Test {
  protected:
    std::filesystem::path tempDir;

    void SetUp() override {
        static std::atomic<uint64_t> counter{0};
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        tempDir =
            std::filesystem::temp_directory_path() / ("reader_book_test_" + std::to_string(stamp) +
                                                      "_" + std::to_string(counter.fetch_add(1)));
        std::filesystem::create_directories(tempDir);
    }

    void TearDown() override {
        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
    }
};
