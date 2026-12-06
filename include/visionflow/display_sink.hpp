#pragma once

#include <string>

#include "visionflow/fps_counter.hpp"
#include "visionflow/frame.hpp"
#include "visionflow/pipeline.hpp"

namespace visionflow {

// Shows frames in an OpenCV window with a frame-ID / observed-FPS overlay.
// Returns Stop when the user presses 'q' or closes the window.
//
// The window is created in the constructor and destroyed in the destructor,
// so construct, use, and destroy this on the main thread.
class DisplaySink : public FrameConsumer {
public:
    // If `playbackFps` > 0, display is paced to that rate (used for video
    // files, which decode faster than real time). Pass 0 for live cameras.
    DisplaySink(std::string windowName, double playbackFps);
    ~DisplaySink() override;

    DisplaySink(const DisplaySink&) = delete;
    DisplaySink& operator=(const DisplaySink&) = delete;
    DisplaySink(DisplaySink&&) = delete;
    DisplaySink& operator=(DisplaySink&&) = delete;

    ConsumerAction consume(Frame& frame) override;

private:
    std::string windowName_;
    Clock::duration framePeriod_;
    FpsCounter fpsCounter_;
};

}  // namespace visionflow
