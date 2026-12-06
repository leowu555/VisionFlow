#include "visionflow/pipeline.hpp"

#include <stdexcept>
#include <utility>

namespace visionflow {

Pipeline::Pipeline(std::unique_ptr<FrameReader> reader, std::size_t queueCapacity)
    : reader_(std::move(reader)), queue_(queueCapacity) {
    if (!reader_) {
        throw std::invalid_argument("Pipeline requires a non-null FrameReader");
    }
}

Pipeline::~Pipeline() {
    requestStop();
    joinCapture();
}

PipelineStats Pipeline::run(FrameConsumer& consumer) {
    if (hasRun_) {
        throw std::logic_error("Pipeline::run() may only be called once");
    }
    hasRun_ = true;

    captureThread_ = std::thread(&Pipeline::captureLoop, this);

    std::uint64_t framesProcessed = 0;
    try {
        Frame frame;
        while (queue_.pop(frame)) {
            ++framesProcessed;
            if (consumer.consume(frame) == ConsumerAction::Stop) {
                requestStop();
                break;
            }
        }
    } catch (...) {
        requestStop();
        joinCapture();
        throw;
    }

    joinCapture();
    if (captureError_) {
        std::rethrow_exception(captureError_);
    }

    return PipelineStats{
        framesCaptured_,
        framesProcessed,
        stopRequested() ? StopReason::StopRequested : StopReason::EndOfStream,
    };
}

void Pipeline::requestStop() {
    stopRequested_.store(true);
    // Closing the queue wakes the capture thread if it is blocked in push()
    // and makes the processing loop's pop() return false once drained.
    queue_.close();
}

bool Pipeline::stopRequested() const noexcept {
    return stopRequested_.load();
}

void Pipeline::captureLoop() noexcept {
    try {
        FrameId nextId = 0;
        while (!stopRequested_.load()) {
            Frame frame;
            if (!reader_->read(frame.image)) {
                break;
            }
            frame.id = nextId++;
            frame.timestamp = Clock::now();
            if (!queue_.push(std::move(frame))) {
                break;
            }
            ++framesCaptured_;
        }
    } catch (...) {
        captureError_ = std::current_exception();
    }
    // Lets the processing loop drain what is left and then exit.
    queue_.close();
}

void Pipeline::joinCapture() {
    if (captureThread_.joinable()) {
        captureThread_.join();
    }
}

}  // namespace visionflow
