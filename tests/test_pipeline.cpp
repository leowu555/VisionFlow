#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <opencv2/core.hpp>

#include "test_harness.hpp"
#include "visionflow/frame_reader.hpp"
#include "visionflow/pipeline.hpp"

namespace {

using namespace std::chrono_literals;
using visionflow::ConsumerAction;
using visionflow::Frame;
using visionflow::FrameId;
using visionflow::Pipeline;
using visionflow::PipelineStats;
using visionflow::StopReason;

constexpr int kInfinite = -1;
constexpr int kNever = -1;

// Observations made by FakeReader. Lives in the test, because the reader
// itself is owned (and destroyed) by the Pipeline.
struct ReaderProbe {
    std::atomic<int> reads{0};
    std::atomic<bool> reachedEnd{false};
    std::atomic<bool> readOnCallerThread{false};
};

// Produces `frameCount` tiny images (or never ends), optionally throwing
// when asked for image number `throwAt`.
class FakeReader : public visionflow::FrameReader {
public:
    FakeReader(ReaderProbe& probe, int frameCount, int throwAt = kNever)
        : probe_(probe),
          frameCount_(frameCount),
          throwAt_(throwAt),
          callerThread_(std::this_thread::get_id()) {}

    bool read(cv::Mat& out) override {
        if (std::this_thread::get_id() == callerThread_) {
            probe_.readOnCallerThread = true;
        }
        const int index = probe_.reads.load();
        if (index == throwAt_) {
            throw std::runtime_error("simulated capture failure");
        }
        if (frameCount_ != kInfinite && index >= frameCount_) {
            probe_.reachedEnd = true;
            return false;
        }
        out = cv::Mat(2, 2, CV_8UC1, cv::Scalar(index % 256));
        ++probe_.reads;
        return true;
    }

private:
    ReaderProbe& probe_;
    int frameCount_;
    int throwAt_;
    std::thread::id callerThread_;
};

// Records every frame it receives. Runs on the thread that calls run(), so
// plain members are safe.
class RecordingConsumer : public visionflow::FrameConsumer {
public:
    int stopAfter{kNever};  // Return Stop after this many frames.
    int throwAt{kNever};    // Throw while handling the frame with this index.
    std::chrono::milliseconds delay{0};
    std::function<void()> onFirstFrame;
    std::function<void()> onEachFrame;

    std::vector<FrameId> ids;
    std::vector<visionflow::Clock::time_point> timestamps;
    bool allFramesHadImages{true};
    bool ranOnCallerThread{true};

    ConsumerAction consume(Frame& frame) override {
        if (std::this_thread::get_id() != callerThread_) {
            ranOnCallerThread = false;
        }
        if (ids.empty() && onFirstFrame) {
            onFirstFrame();
        }
        ids.push_back(frame.id);
        timestamps.push_back(frame.timestamp);
        allFramesHadImages = allFramesHadImages && !frame.image.empty();
        if (onEachFrame) {
            onEachFrame();
        }
        if (delay > 0ms) {
            std::this_thread::sleep_for(delay);
        }
        if (static_cast<int>(ids.size()) - 1 == throwAt) {
            throw std::runtime_error("simulated processing failure");
        }
        if (static_cast<int>(ids.size()) == stopAfter) {
            return ConsumerAction::Stop;
        }
        return ConsumerAction::Continue;
    }

private:
    std::thread::id callerThread_{std::this_thread::get_id()};
};

std::unique_ptr<FakeReader> makeReader(ReaderProbe& probe, int frameCount, int throwAt = kNever) {
    return std::make_unique<FakeReader>(probe, frameCount, throwAt);
}

// Test-only polling helper; returns whether `predicate` became true in time.
template <typename Predicate>
bool waitUntil(Predicate predicate, std::chrono::milliseconds timeout = 5s) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!predicate()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(1ms);
    }
    return true;
}

// After run() returns the capture thread must be gone: the reader is never
// called again.
void checkCaptureHasStopped(const ReaderProbe& probe) {
    const int readsAtReturn = probe.reads.load();
    std::this_thread::sleep_for(50ms);
    CHECK(probe.reads.load() == readsAtReturn);
}

void testRejectsNullReader() {
    bool threw = false;
    try {
        Pipeline pipeline(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);
}

void testRejectsZeroCapacity() {
    ReaderProbe probe;
    bool threw = false;
    try {
        Pipeline pipeline(makeReader(probe, 1), 0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);
}

void testEndOfStreamProcessesEveryFrameInOrder() {
    ReaderProbe probe;
    Pipeline pipeline(makeReader(probe, 20), 4);
    RecordingConsumer consumer;

    const PipelineStats stats = pipeline.run(consumer);

    CHECK(stats.reason == StopReason::EndOfStream);
    CHECK(stats.framesCaptured == 20);
    CHECK(stats.framesProcessed == 20);
    CHECK(probe.reachedEnd);
    CHECK(consumer.ids.size() == 20);
    for (std::size_t i = 0; i < consumer.ids.size(); ++i) {
        CHECK(consumer.ids[i] == i);
    }
    CHECK(std::is_sorted(consumer.timestamps.begin(), consumer.timestamps.end()));
    CHECK(consumer.allFramesHadImages);
    CHECK(!pipeline.stopRequested());
}

void testCaptureRunsOnWorkerAndProcessingOnCaller() {
    ReaderProbe probe;
    Pipeline pipeline(makeReader(probe, 5));
    RecordingConsumer consumer;

    pipeline.run(consumer);

    CHECK(!probe.readOnCallerThread);
    CHECK(consumer.ranOnCallerThread);
}

void testCaptureFinishingClosesQueueAndProcessingDrains() {
    ReaderProbe probe;
    Pipeline pipeline(makeReader(probe, 10), 16);
    RecordingConsumer consumer;
    // Hold the first frame until capture has hit end of stream, so the
    // remaining frames can only be delivered by draining a closed queue.
    bool captureEndedBeforeDrain = false;
    consumer.onFirstFrame = [&] {
        captureEndedBeforeDrain = waitUntil([&] { return probe.reachedEnd.load(); });
    };

    const PipelineStats stats = pipeline.run(consumer);

    CHECK(captureEndedBeforeDrain);
    CHECK(stats.reason == StopReason::EndOfStream);
    CHECK(stats.framesProcessed == 10);
    CHECK(consumer.ids.size() == 10);
}

void testConsumerStopEndsCaptureOfInfiniteSource() {
    constexpr std::size_t kCapacity = 2;
    ReaderProbe probe;
    Pipeline pipeline(makeReader(probe, kInfinite), kCapacity);
    RecordingConsumer consumer;
    consumer.stopAfter = 5;
    consumer.delay = 20ms;  // Slow enough that capture is blocked in push().

    const PipelineStats stats = pipeline.run(consumer);

    CHECK(stats.reason == StopReason::StopRequested);
    CHECK(stats.framesProcessed == 5);
    CHECK(stats.framesCaptured >= 5);
    CHECK(stats.framesCaptured <= 5 + kCapacity);
    CHECK(pipeline.stopRequested());
    checkCaptureHasStopped(probe);
}

void testBackpressureLimitsHowFarCaptureRunsAhead() {
    constexpr int kCapacity = 3;
    ReaderProbe probe;
    Pipeline pipeline(makeReader(probe, kInfinite), kCapacity);
    RecordingConsumer consumer;
    consumer.stopAfter = 15;
    consumer.delay = 5ms;
    int maxLead = 0;
    consumer.onEachFrame = [&] {
        // Frames read so far minus frames handed to the consumer: at most the
        // queue's contents plus one frame waiting in push().
        const int lead = probe.reads.load() - static_cast<int>(consumer.ids.size());
        maxLead = std::max(maxLead, lead);
    };

    pipeline.run(consumer);

    CHECK(maxLead <= kCapacity + 1);
    CHECK(maxLead >= 1);
}

void testExternalStopFromOtherThreadsIsSafeAndRepeatable() {
    ReaderProbe probe;
    Pipeline pipeline(makeReader(probe, kInfinite), 4);
    RecordingConsumer consumer;
    consumer.delay = 1ms;

    std::vector<std::thread> stoppers;
    for (int i = 0; i < 3; ++i) {
        stoppers.emplace_back([&] {
            std::this_thread::sleep_for(50ms);
            pipeline.requestStop();
            pipeline.requestStop();
        });
    }

    const PipelineStats stats = pipeline.run(consumer);
    for (auto& t : stoppers) {
        t.join();
    }
    pipeline.requestStop();

    CHECK(stats.reason == StopReason::StopRequested);
    CHECK(stats.framesProcessed > 0);
    CHECK(pipeline.stopRequested());
    checkCaptureHasStopped(probe);
}

void testStopBeforeRunReturnsImmediately() {
    ReaderProbe probe;
    Pipeline pipeline(makeReader(probe, kInfinite));
    pipeline.requestStop();
    pipeline.requestStop();
    RecordingConsumer consumer;

    const PipelineStats stats = pipeline.run(consumer);

    CHECK(stats.reason == StopReason::StopRequested);
    CHECK(stats.framesProcessed == 0);
    CHECK(probe.reads == 0);
}

void testCaptureErrorIsRethrownAfterDraining() {
    ReaderProbe probe;
    Pipeline pipeline(makeReader(probe, kInfinite, /*throwAt=*/3));
    RecordingConsumer consumer;

    std::string message;
    try {
        pipeline.run(consumer);
    } catch (const std::runtime_error& e) {
        message = e.what();
    }

    CHECK(message == "simulated capture failure");
    CHECK((consumer.ids == std::vector<FrameId>{0, 1, 2}));
}

void testConsumerErrorStopsCaptureAndIsRethrown() {
    ReaderProbe probe;
    Pipeline pipeline(makeReader(probe, kInfinite), 2);
    RecordingConsumer consumer;
    consumer.throwAt = 2;

    std::string message;
    try {
        pipeline.run(consumer);
    } catch (const std::runtime_error& e) {
        message = e.what();
    }

    CHECK(message == "simulated processing failure");
    CHECK(consumer.ids.size() == 3);
    CHECK(pipeline.stopRequested());
    checkCaptureHasStopped(probe);
}

void testRunMayOnlyBeCalledOnce() {
    ReaderProbe probe;
    Pipeline pipeline(makeReader(probe, 1));
    RecordingConsumer consumer;
    pipeline.run(consumer);

    bool threw = false;
    try {
        pipeline.run(consumer);
    } catch (const std::logic_error&) {
        threw = true;
    }
    CHECK(threw);
}

void testDestroyWithoutRunning() {
    ReaderProbe probe;
    {
        Pipeline pipeline(makeReader(probe, kInfinite));
        CHECK(!pipeline.stopRequested());
    }
    CHECK(probe.reads == 0);
}

}  // namespace

int main() {
    return visionflow::test::runTests({
        {"rejects null reader", testRejectsNullReader},
        {"rejects zero capacity", testRejectsZeroCapacity},
        {"end of stream processes every frame in order", testEndOfStreamProcessesEveryFrameInOrder},
        {"capture on worker thread, processing on caller", testCaptureRunsOnWorkerAndProcessingOnCaller},
        {"capture finishing closes queue and processing drains",
         testCaptureFinishingClosesQueueAndProcessingDrains},
        {"consumer stop ends capture of infinite source", testConsumerStopEndsCaptureOfInfiniteSource},
        {"backpressure limits how far capture runs ahead",
         testBackpressureLimitsHowFarCaptureRunsAhead},
        {"external stop from other threads is safe and repeatable",
         testExternalStopFromOtherThreadsIsSafeAndRepeatable},
        {"stop before run returns immediately", testStopBeforeRunReturnsImmediately},
        {"capture error is rethrown after draining", testCaptureErrorIsRethrownAfterDraining},
        {"consumer error stops capture and is rethrown", testConsumerErrorStopsCaptureAndIsRethrown},
        {"run may only be called once", testRunMayOnlyBeCalledOnce},
        {"destroy without running", testDestroyWithoutRunning},
    });
}
