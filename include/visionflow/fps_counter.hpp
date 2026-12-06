#pragma once

#include <chrono>

#include "visionflow/frame.hpp"

namespace visionflow {

// Measures observed FPS over a rolling window of roughly one second.
// Not thread-safe; owned and used by a single thread.
class FpsCounter {
public:
    explicit FpsCounter(Clock::duration window = std::chrono::seconds(1))
        : window_(window), windowStart_(Clock::now()) {}

    void tick(Clock::time_point now) {
        ++framesInWindow_;
        const auto elapsed = now - windowStart_;
        if (elapsed >= window_) {
            const double seconds = std::chrono::duration<double>(elapsed).count();
            fps_ = static_cast<double>(framesInWindow_) / seconds;
            framesInWindow_ = 0;
            windowStart_ = now;
        }
    }

    [[nodiscard]] double fps() const noexcept { return fps_; }

private:
    Clock::duration window_;
    Clock::time_point windowStart_;
    int framesInWindow_{0};
    double fps_{0.0};
};

}  // namespace visionflow
