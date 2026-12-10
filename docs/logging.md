# Logging Library

This library provides a simple logging system based on `spdlog`. It outputs log messages
to the console and to a rotating log file. It supports log levels, timestamps, thread
identification, and automatic log file rotation.

## 1. Usage

### Initialization

Include the header and initialize the logger at application startup.

```cpp
#include "Logging.hpp"

int main()
{
    auto logger = Logging::Init();

    logger->info("Application started");
    logger->debug("Debug message");
    logger->warn("Warning message");
    logger->error("An error occurred");

    return 0;
}
```

`Logging::Init()` performs the following operations:

- Creates the `logs/` directory if it does not exist.
- Configures console output with colors.
- Configures file output in `logs/app.log`.
- Creates and registers the logger globally.
- Sets the default logging level to `debug`.

### Using the global logger

After initialization, the logger can also be accessed through `spdlog` without explicitly
passing the logger instance.

```cpp
#include <spdlog/spdlog.h>

int main()
{
    auto logger = Logging::Init();

    spdlog::info("Application started");
    spdlog::warn("Something may be wrong");
    spdlog::error("Operation failed");

    return 0;
}
```

Both approaches use the same registered default logger.

### Logging with formatting

The library supports formatted messages provided by `spdlog`.

```cpp
int userId = 42;
std::string filename = "audio.mp3";

logger->info("User ID: {}", userId);
logger->debug("Opening file: {}", filename);
logger->error("Failed to open file: {}", filename);
```

### Available log levels

```cpp
logger->trace("Trace message");
logger->debug("Debug message");
logger->info("Information message");
logger->warn("Warning message");
logger->error("Error message");
logger->critical("Critical error");
```

The default logging level is `debug`. Messages below the configured level are ignored.

## 2. Logger Configuration

The logger uses two output destinations:

- Console: colored output to the standard output stream.
- File: output to `logs/app.log`.

### Log file rotation

The file sink uses rotating log files.

| Setting                 | Value     |
| ----------------------- | --------- |
| Maximum file size       | 5 MB      |
| Maximum number of files | 5         |
| Log directory           | `logs/`   |
| Log filename            | `app.log` |

When the current log file reaches its size limit, it is rotated. Older files are retained
up to the configured maximum.

### Log format

Each message follows this format:

```text
[2026-12-10 14:30:25.123] [info] [thread 1234] [app] Application started
```

The format contains:

- Date and time, including milliseconds.
- Log level.
- Thread ID.
- Logger name.
- Log message.

### Flush behavior

The logger automatically flushes its output when a warning or more severe message is
written.

This means that messages with the following levels trigger a flush:

- `warn`
- `error`
- `critical`

## 3. API Reference

### `Logging::Init()`

```cpp
std::shared_ptr<spdlog::logger> Init();
```

Initializes and configures the logging system.

Returns: A shared pointer to the initialized logger.

Operations performed:

- Creates the log directory.
- Configures console and file sinks.
- Sets the log format and logging level.
- Registers the logger globally.
- Sets it as the default logger.

Call this function once during application startup, before writing log messages.

## 4. Thread Safety

The library uses the thread-safe (`_mt`) implementations of the console and rotating file
sinks.

This allows multiple threads to write log messages through the same logger instance.

The logger can be shared between application components without requiring additional
synchronization for logging operations.

## 5. Dependencies

- spdlog — logging functionality, formatting, and output sinks.
- C++ Standard Library — filesystem operations and smart pointers.
