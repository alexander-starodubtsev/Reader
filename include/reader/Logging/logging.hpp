#pragma once

#include <memory>
#include <filesystem>

#include <spdlog/spdlog.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/sinks/rotating_file_sink.h>

/**
 * @namespace Logging
 * @brief Provides application logging initialization and configuration.
 */

/**
 * @brief Initializes and configures the application logger.
 *
 * Creates a logger with console and rotating file output.
 *
 * The log directory is created automatically if it does not exist.
 *
 * Logger configuration:
 * - Console output with colored log levels.
 * - File output to `logs/app.log`.
 * - Maximum log file size: 5 MB.
 * - Maximum number of rotated files: 5.
 * - Default logging level: debug.
 * - Automatic flushing on warning and error messages.
 *
 * Log messages include the timestamp, log level, thread ID,
 * logger name, and message content.
 *
 * The created logger is registered globally and set as the
 * default logger. It can be used either through the returned
 * shared pointer or through the global spdlog interface.
 *
 * @return Shared pointer to the initialized logger.
 *
 * @note Call this function once during application startup,
 *       before writing log messages.
 *
 * @throws std::filesystem::filesystem_error If the log directory
 *         cannot be created.
 * @throws spdlog::spdlog_ex If logger initialization fails.
 *
 * @code
 * auto logger = Logging::Init();
 *
 * logger->info("Application started");
 * logger->debug("Debug message");
 * logger->warn("Warning message");
 * logger->error("An error occurred");
 * @endcode
 *
 * @see spdlog::logger
 */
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
