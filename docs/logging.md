# Logging

The `Logging` namespace provides a centralized application logging system using
[spdlog](<https://github.com/gabime/spdlog>).

## Initialization

Initialize the logger once during application startup using `Logging::Init()`.

```cpp
Logging::Init();
```

This creates and configures the application logger with console and rotating file output.

## Accessing the Logger

Use `Logging::Get()` to retrieve the initialized logger wherever logging is required.

```cpp
auto logger = Logging::Get();

logger->info("Application started");
logger->debug("Debug message");
logger->warn("Warning message");
logger->error("An error occurred");
```

Alternatively, use the global spdlog interface:

```cpp
spdlog::info("Application started");
```

## Configuration

The logger uses the following default configuration:

- **Log file:** `logs/app.log`
- **Maximum file size:** 5 MB
- **Rotated files:** 5
- **Default log level:** Debug
- **Outputs:** Console and file
- **Automatic flushing:** Warning level and above

The `logs` directory is created automatically if it does not exist.

## Important Notes

- Always call `Logging::Init()` before using `Logging::Get()`.
- Initialize the logger only once during application startup.
- Calling `Logging::Get()` before initialization throws `std::runtime_error`.
- The returned logger is a `std::shared_ptr<spdlog::logger>` and can be safely shared
between application components.

For additional information about logging methods and configuration, refer to the [spdlog
documentation](<https://github.com/gabime/spdlog>).
