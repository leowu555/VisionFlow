#include "visionflow/display_sink.hpp"

#include <algorithm>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <utility>

#include <opencv2/highgui.hpp>
#include <opencv2/imgproc.hpp>

namespace visionflow {

namespace {

constexpr int kQuitKey = 'q';

void drawOverlay(cv::Mat& image, FrameId id, double observedFps) {
    std::ostringstream text;
    text << "Frame " << id << " | FPS " << std::fixed << std::setprecision(1) << observedFps;

    const cv::Point origin{10, 30};
    cv::putText(image, text.str(), origin, cv::FONT_HERSHEY_SIMPLEX, 0.8, cv::Scalar(0, 0, 0), 4,
                cv::LINE_AA);
    cv::putText(image, text.str(), origin, cv::FONT_HERSHEY_SIMPLEX, 0.8,
                cv::Scalar(0, 255, 0), 2, cv::LINE_AA);
}

Clock::duration periodFor(double fps) {
    if (fps <= 0.0) {
        return Clock::duration::zero();
    }
    return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / fps));
}

}  // namespace

DisplaySink::DisplaySink(std::string windowName, double playbackFps)
    : windowName_(std::move(windowName)), framePeriod_(periodFor(playbackFps)) {
    cv::namedWindow(windowName_, cv::WINDOW_AUTOSIZE);
}

DisplaySink::~DisplaySink() {
    cv::destroyWindow(windowName_);
}

ConsumerAction DisplaySink::consume(Frame& frame) {
    const auto start = Clock::now();
    fpsCounter_.tick(start);

    cv::Mat display = frame.image.clone();
    drawOverlay(display, frame.id, fpsCounter_.fps());
    cv::imshow(windowName_, display);

    int delayMs = 1;
    if (framePeriod_ > Clock::duration::zero()) {
        const auto remaining = framePeriod_ - (Clock::now() - start);
        delayMs = std::max(
            1, static_cast<int>(
                   std::chrono::duration_cast<std::chrono::milliseconds>(remaining).count()));
    }

    const int key = cv::waitKey(delayMs);
    if ((key & 0xFF) == kQuitKey) {
        std::cout << "Quit requested at frame " << frame.id << ".\n";
        return ConsumerAction::Stop;
    }
    if (cv::getWindowProperty(windowName_, cv::WND_PROP_VISIBLE) < 1.0) {
        std::cout << "Window closed at frame " << frame.id << ".\n";
        return ConsumerAction::Stop;
    }
    return ConsumerAction::Continue;
}

}  // namespace visionflow
