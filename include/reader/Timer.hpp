#pragma once

/**
 * @file
 * @brief Scoped elapsed-time measurement helper.
 * @addtogroup group_shared
 * @{
 */

#include <chrono>
#include <iostream>
#include <string>

/**
 * @brief A simple utility for measuring and printing elapsed time.
 *
 * Measures the time elapsed since construction or the previous measurement.
 * Results are printed to the standard output.
 *
 * @code
 * ScopedTimer timer;
 *
 * // Perform some operation
 *
 * timer("Operation completed");
 *
 * // Measure another operation
 * timer("Second operation completed");
 * @endcode
 */
class ScopedTimer {
  public:
    using Clock = std::chrono::steady_clock;

    /**
     * @brief Creates a timer and starts measuring time.
     */
    ScopedTimer() : start_(Clock::now()) {}

    /**
     * @brief Prints the elapsed time and restarts the timer.
     *
     * @param name Description of the measured operation.
     *
     * @code
     * ScopedTimer timer;
     * timer("Audio decoding");
     * @endcode
     */
    void operator()(const std::string& name) {
        auto end = Clock::now();
        auto elapsed = end - start_;

        auto us = std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count();

        const auto hours = us / 3'600'000'000;
        us %= 3'600'000'000;

        const auto minutes = us / 60'000'000;
        us %= 60'000'000;

        const auto seconds = us / 1'000'000;
        us %= 1'000'000;

        const auto milliseconds = us / 1'000;
        us %= 1'000;

        std::cout << "[TIMER] " << name << ": ";

        if (hours != 0) {
            std::cout << hours << "h ";
        }
        if (minutes != 0) {
            std::cout << minutes << "m ";
        }
        if (seconds != 0) {
            std::cout << seconds << "s ";
        }
        if (milliseconds != 0) {
            std::cout << milliseconds << "ms ";
        }
        if ((us != 0) ||
            ((hours == 0) && (minutes == 0) && (seconds == 0) && (milliseconds == 0))) {
            std::cout << us << "us";
        }

        std::cout << '\n';

        start_ = Clock::now();
    }

  private:
    Clock::time_point start_;
};

/** @} */ // group_shared
