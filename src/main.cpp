#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <string>
#include <utility>

#include <opencv2/core.hpp>

#include "visionflow/display_sink.hpp"
#include "visionflow/pipeline.hpp"
#include "visionflow/video_source.hpp"

namespace {

constexpr const char* kWindowName = "VisionFlow";

void printUsage(const char* program) {
    std::cout << "Usage: " << program << " [camera-index | video-file]\n"
              << "  camera-index  Non-negative integer webcam index (default: 0)\n"
              << "  video-file    Path to a video file\n"
              << "Press 'q' in the video window to quit.\n";
}

bool isNonNegativeInteger(const std::string& text) {
    return !text.empty() &&
           std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isdigit(c); });
}

std::unique_ptr<visionflow::VideoSource> openSource(int argc, char** argv) {
    if (argc < 2) {
        return std::make_unique<visionflow::VideoSource>(0);
    }
    const std::string arg = argv[1];
    if (isNonNegativeInteger(arg)) {
        return std::make_unique<visionflow::VideoSource>(std::stoi(arg));
    }
    return std::make_unique<visionflow::VideoSource>(arg);
}

int run(int argc, char** argv) {
    auto source = openSource(argc, argv);

    std::cout << "Opened " << source->description() << ": " << source->width() << "x"
              << source->height() << " @ " << source->fps() << " FPS (reported)\n";

    // Video files decode far faster than real time, so pace them to their
    // native frame rate. Cameras are naturally paced by the device.
    const double playbackFps = source->isFile() ? source->fps() : 0.0;

    visionflow::DisplaySink display(kWindowName, playbackFps);
    visionflow::Pipeline pipeline(std::move(source), visionflow::kDefaultQueueCapacity);

    const visionflow::PipelineStats stats = pipeline.run(display);

    if (stats.reason == visionflow::StopReason::EndOfStream) {
        std::cout << "End of stream after " << stats.framesProcessed << " frames.\n";
    } else {
        std::cout << "Stopped after displaying " << stats.framesProcessed << " of "
                  << stats.framesCaptured << " captured frames.\n";
    }
    return EXIT_SUCCESS;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 2) {
        printUsage(argv[0]);
        return EXIT_FAILURE;
    }
    if (argc == 2) {
        const std::string arg = argv[1];
        if (arg == "-h" || arg == "--help") {
            printUsage(argv[0]);
            return EXIT_SUCCESS;
        }
    }

    try {
        return run(argc, argv);
    } catch (const cv::Exception& e) {
        std::cerr << "OpenCV error: " << e.what() << '\n';
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << '\n';
    }
    return EXIT_FAILURE;
}
