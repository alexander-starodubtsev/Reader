#pragma once

#include <memory>
#include <filesystem>

#include <spdlog/spdlog.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/sinks/rotating_file_sink.h>

namespace Logging
{
    inline std::shared_ptr<spdlog::logger> Init()
    {
        // Create logs directory
        std::filesystem::create_directories("logs");

        // Console sink
        auto console_sink =
            std::make_shared<spdlog::sinks::stdout_color_sink_mt>();

        // Rotating file sink
        constexpr std::size_t max_file_size = 5 * 1024 * 1024; // 5 MB
        constexpr std::size_t max_files = 5;

        auto file_sink =
            std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
                "logs/app.log",
                max_file_size,
                max_files
            );

        // Create logger
        auto logger = std::make_shared<spdlog::logger>(
            "app",
            spdlog::sinks_init_list{
                console_sink,
                file_sink
            }
        );

        // Log format
        logger->set_pattern(
            "[%Y-%m-%d %H:%M:%S.%e] "
            "[%^%l%$] "
            "[thread %t] "
            "[%n] %v"
        );

        // Default logging level
        logger->set_level(spdlog::level::debug);

        // Flush on warnings and errors
        logger->flush_on(spdlog::level::warn);

        // Register globally
        spdlog::register_logger(logger);
        spdlog::set_default_logger(logger);

        return logger;
    }
}
