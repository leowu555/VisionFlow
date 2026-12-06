#pragma once

#include <opencv2/core/mat.hpp>

namespace visionflow {

// Something that produces raw images, one at a time. VideoSource is the real
// implementation; tests provide fakes so the pipeline can run without a
// camera or video file.
class FrameReader {
public:
    virtual ~FrameReader() = default;

    // Reads the next image into `out`. Returns false at end of stream.
    [[nodiscard]] virtual bool read(cv::Mat& out) = 0;

protected:
    FrameReader() = default;
    FrameReader(const FrameReader&) = default;
    FrameReader& operator=(const FrameReader&) = default;
    FrameReader(FrameReader&&) = default;
    FrameReader& operator=(FrameReader&&) = default;
};

}  // namespace visionflow
