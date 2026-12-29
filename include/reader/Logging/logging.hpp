#pragma once

/**
 * @addtogroup group_shared
 * @{
 */

#include <cstddef>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

/**
 * @namespace Logging
 * @brief Provides application logging initialization and access.
 */
namespace Logging {

/**
 * @brief Configuration for Logging::Init().
 */
struct Config {
    /// Directory where the log file is created (created automatically).
    std::string directory = "logs";
    /// Log file name inside @ref directory. Empty disables file output.
    std::string fileName = "app.log";
    /// Maximum size of one log file before rotation.
    std::size_t maxFileSize = static_cast<std::size_t>(5) * 1024U * 1024U;
    /// Number of rotated log files kept on disk.
    std::size_t maxFiles = 5;
    /// Minimum severity written to the logger.
    spdlog::level::level_enum level = spdlog::level::debug;
    /// Whether to also write colored log messages to stdout.
    bool console = true;
};

/**
 * @brief Initializes and configures the application logger.
 *
 * Creates a logger with optional console output and rotating file output.
 * If a logger named "app" already exists, it is reused and returned.
 *
 * @param config Logger configuration. Defaults preserve the original
 *        `logs/app.log`, debug-level, 5 MB × 5 files behavior.
 * @return Shared pointer to the initialized logger.
 *
 * @note Call this function once during application startup, before writing
 *       log messages.
 *
 * @throws std::filesystem::filesystem_error If the log directory cannot be
 *         created.
 * @throws spdlog::spdlog_ex If logger initialization fails.
 *
 * @code
 * Logging::Config config;
 * config.directory = "/var/log/reader";
 * config.level = spdlog::level::info;
 * auto logger = Logging::Init(config);
 * logger->info("Application started");
 * @endcode
 *
 * @see Logging::Get()
 * @see spdlog::logger
 */
inline std::shared_ptr<spdlog::logger> Init(const Config& config = Config{}) {
    if (auto existing = spdlog::get("app")) {
        spdlog::set_default_logger(existing);
        return existing;
    }

    std::vector<spdlog::sink_ptr> sinks;

    if (config.console) {
        sinks.push_back(std::make_shared<spdlog::sinks::stdout_color_sink_mt>());
    }

    if (!config.fileName.empty()) {
        const std::filesystem::path directory(config.directory);
        if (!directory.empty()) {
            std::filesystem::create_directories(directory);
        }
        const std::filesystem::path logPath = directory / config.fileName;
        sinks.push_back(std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
            logPath.string(), config.maxFileSize, config.maxFiles));
    }

    if (sinks.empty()) {
        throw std::runtime_error("Logging::Init: no output sinks configured");
    }

    auto logger = std::make_shared<spdlog::logger>("app", sinks.begin(), sinks.end());

    // Log format
    logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] "
                        "[%^%l%$] "
                        "[thread %t] "
                        "[%n] %v");

    logger->set_level(config.level);
    logger->flush_on(spdlog::level::warn);

    spdlog::register_logger(logger);
    spdlog::set_default_logger(logger);

    return logger;
}

inline std::shared_ptr<spdlog::logger> Get() {
    auto logger = spdlog::get("app");

    if (!logger) {
        throw std::runtime_error("Logger is not initialized. Call Logging::Init() first.");
    }

    return logger;
}
} // namespace Logging

/** @} */ // group_shared
