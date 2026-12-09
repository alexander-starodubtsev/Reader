#pragma once

#include <chrono>
#include <iostream>
#include <string>

class ScopedTimer {
  public:
    using Clock = std::chrono::steady_clock;

    ScopedTimer() : start_(Clock::now()) {}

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

        if (hours)
            std::cout << hours << "h ";
        if (minutes)
            std::cout << minutes << "m ";
        if (seconds)
            std::cout << seconds << "s ";
        if (milliseconds)
            std::cout << milliseconds << "ms ";
        if (us || (!hours && !minutes && !seconds && !milliseconds))
            std::cout << us << "us";

        std::cout << '\n';

        start_ = Clock::now();
    }

  private:
    Clock::time_point start_;
};
