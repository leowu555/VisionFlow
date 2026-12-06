#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <thread>

#include "visionflow/bounded_queue.hpp"
#include "visionflow/frame.hpp"
#include "visionflow/frame_reader.hpp"

namespace visionflow {

inline constexpr std::size_t kDefaultQueueCapacity = 8;

enum class ConsumerAction { Continue, Stop };

// Receives frames on the processing thread, one at a time, in capture order.
class FrameConsumer {
public:
    virtual ~FrameConsumer() = default;

    // Returning Stop asks the pipeline to shut down; no further frames are
    // delivered after that.
    virtual ConsumerAction consume(Frame& frame) = 0;

protected:
    FrameConsumer() = default;
    FrameConsumer(const FrameConsumer&) = default;
    FrameConsumer& operator=(const FrameConsumer&) = default;
    FrameConsumer(FrameConsumer&&) = default;
    FrameConsumer& operator=(FrameConsumer&&) = default;
};

enum class StopReason {
    EndOfStream,    // The reader ran out of frames and every queued frame was processed.
    StopRequested,  // The consumer returned Stop, or requestStop() was called.
};

struct PipelineStats {
    std::uint64_t framesCaptured{0};   // Frames read and pushed into the queue.
    std::uint64_t framesProcessed{0};  // Frames handed to the consumer.
    StopReason reason{StopReason::EndOfStream};
};

// Producer/consumer video pipeline:
//
//   FrameReader -> capture thread -> BoundedQueue<Frame> -> processing (caller's thread)
//
// The capture thread is owned by the pipeline. The consumer runs on the thread
// that calls run(), because GUI toolkits such as macOS Cocoa (used by OpenCV's
// highgui) only allow windowing calls from the main thread.
class Pipeline {
public:
    explicit Pipeline(std::unique_ptr<FrameReader> reader,
                      std::size_t queueCapacity = kDefaultQueueCapacity);

    // Stops and joins the capture thread if it is still running.
    ~Pipeline();

    Pipeline(const Pipeline&) = delete;
    Pipeline& operator=(const Pipeline&) = delete;
    Pipeline(Pipeline&&) = delete;
    Pipeline& operator=(Pipeline&&) = delete;

    // Starts the capture thread and feeds frames to `consumer` on the calling
    // thread until end of stream or a stop request. The capture thread is
    // always joined before this returns or throws. Exceptions from the reader
    // or the consumer are rethrown here. May be called only once.
    PipelineStats run(FrameConsumer& consumer);

    // Asks the pipeline to stop. Safe to call from any thread, any number of
    // times, before, during, or after run().
    void requestStop();

    [[nodiscard]] bool stopRequested() const noexcept;

private:
    void captureLoop() noexcept;
    void joinCapture();

    std::unique_ptr<FrameReader> reader_;
    BoundedQueue<Frame> queue_;
    std::atomic<bool> stopRequested_{false};
    bool hasRun_{false};

    // Written only by the capture thread; read only after it has been joined.
    std::uint64_t framesCaptured_{0};
    std::exception_ptr captureError_;

    std::thread captureThread_;
};

}  // namespace visionflow
