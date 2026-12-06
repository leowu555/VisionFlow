# VisionFlow

VisionFlow is a real-time, distributed computer vision platform written primarily in modern C++.
The long-term goal is a system that ingests video from many sources, runs vision workloads on the
frames, and distributes that work across processes and machines with low latency.

The project is built incrementally, one phase at a time. Each phase leaves the repository in a
working state.

## Phase 1 — video ingestion foundation

Phase 1 implemented a single-process, single-threaded video viewer (Phase 3 later split its loop
across two threads):

- `visionflow::Frame` (`include/visionflow/frame.hpp`): a frame ID, a `std::chrono::steady_clock`
  capture timestamp, and the `cv::Mat` image.
- `visionflow::VideoSource` (`include/visionflow/video_source.hpp`, `src/video_source.cpp`): an
  RAII wrapper around `cv::VideoCapture` that opens a webcam or video file, reads frames, exposes
  the reported FPS, width, and height, and releases the source on destruction.
- `src/main.cpp`: opens a source, reads frames in a loop, stamps each with a monotonically
  increasing ID and a timestamp, displays it with an overlay of the frame ID and observed FPS, and
  exits cleanly on `q`, on window close, or at end of stream.

## Phase 2 — thread-safe bounded queue

`visionflow::BoundedQueue<T>` (`include/visionflow/bounded_queue.hpp`) is a header-only,
fixed-capacity FIFO queue built on `std::mutex`, `std::condition_variable`, and `std::deque`. It is
the building block later phases will use to hand `Frame` objects from a capture thread to
processing threads. Phase 3 uses it between the capture and processing threads.

**Why bounded?** Capture and processing run at different speeds. An unbounded queue between them
grows without limit whenever processing falls behind, consuming memory and adding latency.

**Backpressure** is what a bounded queue gives you instead: when the queue is full, `push()` blocks
the producer until a consumer makes room, so a slow consumer automatically slows the producer down.
`try_push()` is the non-blocking alternative: it returns `false` when full, letting the caller
decide what to do (for example, drop the frame).

**`close()`** marks the end of the stream. After it is called:

- no new items are accepted (`push()` and `try_push()` return `false`);
- every thread blocked in `push()` or `pop()` wakes up;
- items already queued can still be drained, and `pop()` returns `false` only once the queue is
  both closed and empty.

Calling `close()` more than once is harmless.

Items are moved in and out, so move-only types and `Frame` (whose `cv::Mat` pixels are shared, not
copied) work without deep copies. If a push fails, the item passed to it is discarded.

### Running the tests

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Or run a test binary directly for per-test output, e.g. `./build/tests/test_bounded_queue` or
`./build/tests/test_pipeline`. Tests are built by default; pass `-DVISIONFLOW_BUILD_TESTS=OFF` to
skip them.

## Phase 3 — producer/consumer pipeline

The video loop is now split across two threads that communicate only through a
`BoundedQueue<Frame>`:

```
  VideoSource (FrameReader)
        |  read()
        v
  +----------------+      push()      +-------------------------+
  | capture thread | ---------------> | BoundedQueue<Frame> (8) |
  +----------------+   blocks when    +-------------------------+
   assigns id +        full                        | pop()
   timestamp                                       v
                                      +-------------------------+
                                      | processing thread       |
                                      | (main thread)           |
                                      |  DisplaySink: overlay,  |
                                      |  imshow, 'q', close     |
                                      +-------------------------+
```

- `visionflow::Pipeline` (`include/visionflow/pipeline.hpp`) owns the frame reader, the queue, the
  capture thread, and the shutdown flag. `run(consumer)` starts capture and runs the consumer loop
  on the calling thread.
- `visionflow::FrameReader` is the interface the capture thread reads from; `VideoSource`
  implements it. `visionflow::FrameConsumer` is the interface the processing loop delivers to;
  `visionflow::DisplaySink` implements it with the Phase 1 overlay and key handling.
- Processing runs on the main thread rather than a second worker because OpenCV's macOS window
  backend (Cocoa) only allows windowing calls from the main thread.

**Why separate capture and processing?** Reading from a camera or decoder and processing a frame
take different, variable amounts of time. On separate threads, capture of frame N+1 overlaps
processing of frame N, and later phases can make the processing side heavier (detection, tracking)
without rewriting the capture code.

**Backpressure.** The queue holds at most `kDefaultQueueCapacity` (8) frames. If processing is
slower than capture, the queue fills and the capture thread blocks in `push()` until a frame is
consumed, so memory use stays bounded and capture never runs more than about 8 frames ahead.
No frames are dropped in this phase.

**Shutdown flow.** Every path ends the same way: the queue gets closed, both loops exit, and the
capture thread is joined before `run()` returns.

- *End of video / capture failure:* the reader returns no frame (or throws). The capture thread
  closes the queue and exits. The processing loop displays the frames still queued, then `pop()`
  returns `false` and `run()` returns. A reader exception is rethrown from `run()`.
- *`q` or window closed:* `DisplaySink` returns `Stop`. The pipeline calls `requestStop()`, which
  sets an atomic stop flag and closes the queue. A capture thread blocked in `push()` wakes and
  exits; one inside `read()` sees the flag after that read returns.
- *Exception in processing:* the pipeline requests stop, joins the capture thread, and rethrows.
- `requestStop()` is safe to call from any thread, any number of times. The `Pipeline` destructor
  also stops and joins, as a backstop.

### Manual test procedure (webcam and keyboard)

These need a camera and a person, so they are not covered by the automated tests.

1. `./build/visionflow` — the webcam opens (grant camera permission on first run). The overlay
   shows an increasing frame number and an FPS near the camera's rate.
2. Press `q` with the video window focused. Expect `Quit requested at frame N.` then
   `Stopped after displaying N+1 of M captured frames.`, and the process exits promptly with code 0
   (`echo $?`).
3. Run again and close the window with its close button. Expect `Window closed at frame N.` and a
   clean exit.
4. `./build/visionflow 1` with a second camera (or expect a clear "Failed to open camera 1" error
   without one).
5. `./build/visionflow assets/<video>` — plays at its native rate and exits with
   `End of stream after N frames.` Pressing `q` mid-video also exits cleanly.

There is no machine learning, networking, or persistence yet.

## Project layout

```
CMakeLists.txt
include/visionflow/   Public headers
src/                  Library sources and the application entry point
tests/                Test executables (registered with CTest)
assets/               Local sample videos (video files here are git-ignored)
```

## Dependencies

- A C++20 compiler (Apple Clang 14+, GCC 10+, or MSVC 2019 16.10+)
- CMake 3.16+
- OpenCV 4.x or 5.x (verified with 5.1) with the `core`, `imgproc`, `videoio`, and `highgui` modules

macOS (Homebrew):

```sh
brew install cmake opencv
```

Ubuntu/Debian:

```sh
sudo apt install build-essential cmake libopencv-dev
```

## Build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

If CMake cannot find OpenCV, point it at the install, e.g.
`-DOpenCV_DIR=$(brew --prefix opencv)/lib/cmake/opencv5` (or `opencv4` for OpenCV 4.x).

## Run

```sh
./build/visionflow                 # default webcam (index 0)
./build/visionflow 1               # webcam at index 1
./build/visionflow assets/demo.mp4 # video file
./build/visionflow --help
```

Press `q` in the video window to quit. Video files are played back at their native frame rate.

On macOS, the terminal app you launch from needs camera permission
(System Settings → Privacy & Security → Camera) to open a webcam.
