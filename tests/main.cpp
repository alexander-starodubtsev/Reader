#include "reader/Logging/logging.hpp"
#include <gtest/gtest.h>

#include <cstdio>
#include <exception>

int main(int argc, char** argv) {
    try {
        auto logger = Logging::Init();

        ::testing::InitGoogleTest(&argc, argv);

        return RUN_ALL_TESTS();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Fatal error: %s\n", error.what());
        return 1;
    } catch (...) {
        std::fprintf(stderr, "Fatal unknown error\n");
        return 1;
    }
}
