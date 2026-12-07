# VisionFlow

VisionFlow is a real-time computer vision platform I'm building in modern C++ (C++20, OpenCV).
The end goal is a distributed system: video comes in from cameras and files, frames get run
through detection and tracking, and the work is spread across processes and machines while
keeping latency low.

I'm building it in small phases, and each one leaves the project in a working, tested state.
Right now it's a multithreaded video pipeline with live-stream handling. There's no ML or
networking yet.

## Status

- [x] Phase 1: video ingestion from a webcam or video file, with an FPS overlay
- [x] Phase 2: thread-safe bounded queue with blocking, non-blocking, and close/drain operations
- [x] Phase 3: capture and display split into a producer/consumer pipeline with clean shutdown
- [x] Phase 4: frame dropping for live cameras, and capture-to-display latency tracking
- [ ] Object detection (OpenCV DNN or ONNX Runtime)
- [ ] Multiple processing workers
- [ ] Tracking across frames
- [ ] Networking / distributed processing
- [ ] Storage and API for results
- [ ] Docker packaging

## Quick start

You need a C++20 compiler, CMake 3.16+, and OpenCV 4 or 5 (I'm on 5.1 from Homebrew).

```sh
# macOS
brew install cmake opencv
# Ubuntu / Debian
sudo apt install build-essential cmake libopencv-dev
```

Build and run the tests:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

If CMake can't find OpenCV, pass
`-DOpenCV_DIR=$(brew --prefix opencv)/lib/cmake/opencv5` (use `opencv4` for OpenCV 4).

Run it:

```sh
./build/visionflow                      # webcam 0
./build/visionflow 1                    # webcam 1
./build/visionflow path/to/video.mp4    # video file
./build/visionflow --help
```

Press `q` or close the window to quit. On macOS, your terminal needs camera access the first time
(System Settings > Privacy & Security > Camera).

There are two options for experimenting with how the pipeline behaves under load:

```sh
./build/visionflow --simulate-work-ms 80          # pretend each frame takes 80 ms to process
./build/visionflow --overflow block               # never drop frames, even on a camera
./build/visionflow --overflow drop-oldest clip.mp4
```

`--simulate-work-ms` is a placeholder for the detection step that comes later. It just sleeps
before each frame is shown.

## How it works

```
  VideoSource
      |  read()
      v
  capture thread  -- stamps each frame with an ID and a steady_clock timestamp
      |  push()
      v
  BoundedQueue<Frame>
      |  pop()
      v
  main thread: DisplaySink  -- overlay, imshow, 'q' / window close
```

Capture runs on its own thread and hands frames to the main thread through a fixed-size,
thread-safe queue (`BoundedQueue<T>`, built on a mutex, two condition variables, and a
`std::deque`). Display has to stay on the main thread, because OpenCV's macOS window backend
crashes if `imshow` is called from anywhere else. I checked this: it throws an `NSException`.

`Pipeline` owns the source, the queue, and the capture thread. It takes any `FrameReader` as input
and any `FrameConsumer` as output, which means the tests can drive the real threading code with
fake cameras and fake consumers.

What happens when the queue fills up depends on the source:

| Source      | Policy        | Queue size | When processing falls behind                       |
|-------------|---------------|------------|----------------------------------------------------|
| Video file  | `block`       | 8          | capture waits, so no frames are lost               |
| Camera      | `drop-oldest` | 2          | the oldest queued frame is thrown away, so the view stays close to live |

For a file you want every frame. For a camera you'd rather skip frames than fall seconds behind
reality. The camera queue is small on purpose, since each frame sitting in it adds one frame
period of delay.

Shutdown works the same way no matter how it starts (`q`, closing the window, end of video, an
error): the queue is closed, which wakes any thread waiting on it, and the capture thread is
joined before `run()` returns. At the end of a video, frames still in the queue are displayed
before the program exits. When you quit, they're discarded. No thread is ever detached.

The overlay shows frame ID, FPS, average capture-to-display latency over the last second, and the
number of frames dropped so far:

```
Frame 812 | FPS 29.9 | Lat 41 ms | Drop 37
```

On exit it prints where every frame went. The numbers always add up:
`captured = displayed + dropped + discarded`.

## Results so far

These are measured on an Apple Silicon Mac with a generated 640x480, 30 FPS, 150-frame (5 second)
test video, using a Release build.

| Run                                              | Wall time | Displayed | Dropped | Avg latency | Max latency |
|--------------------------------------------------|-----------|-----------|---------|-------------|-------------|
| default (`block`)                                | 5.96 s    | 150       | 0       | 324 ms      | 361 ms      |
| `--simulate-work-ms 20`                          | 5.64 s    | 150       | 0       | 336 ms      | 360 ms      |
| `--simulate-work-ms 100`                         | 17.74 s   | 150       | 0       | 1117 ms     | 1200 ms     |
| `--overflow drop-oldest --simulate-work-ms 100`  | 0.57 s    | 3         | 147     | 248 ms      | 385 ms      |

Playback runs at the right speed: 150 frames at 30 FPS take 5 seconds, plus about half a second
of startup. Adding 20 ms of work per frame doesn't slow it down, because the pacing absorbs it.

Blocking never loses a frame, but it builds a backlog. With a file, decoding is far faster than
display, so the queue stays full: 8 frames waiting, about 270 ms of video, which is where the
~320 ms latency comes from. With 100 ms of work per frame, the backlog grows past a second. On a
live camera, that backlog would be lag you can actually see.

Drop-oldest keeps latency bounded. Under the same 100 ms load it stays around 250 ms, but most
frames get skipped. That's the right trade for a camera and the wrong one for a file, which is
why each source gets a different default.

There are 44 automated tests across three executables, and they run in about 2 seconds:

| Test binary            | Tests | Covers |
|------------------------|-------|--------|
| `test_bounded_queue`   | 22    | FIFO order, blocking and wakeups, close/drain, drop-oldest eviction, move-only types, a 4x4 producer/consumer stress test |
| `test_pipeline`        | 18    | end of stream, stop requests from any thread, exceptions on either thread, backpressure limits, drop accounting, drop-oldest vs. block latency |
| `test_latency_tracker` | 4     | averages, maxima, and window resets |

To check that the tests actually catch bugs, I broke the code on purpose in a few ways: removed
the wakeups in `close()`, skipped closing the queue on shutdown, ignored the stop flag, stopped
counting drops, and evicted the newest frame instead of the oldest. Every one of those made a
test fail or hang (CTest's 30 s timeout turns a hang into a failure).

Webcam numbers aren't in the table yet. Everything above comes from video files and the
automated tests.

## Project layout

```
include/visionflow/
  frame.hpp             Frame: id, capture timestamp, cv::Mat
  frame_reader.hpp      interface for anything that produces images
  video_source.hpp      webcam / video file reader (wraps cv::VideoCapture)
  bounded_queue.hpp     thread-safe bounded queue (header-only)
  pipeline.hpp          capture thread + queue + shutdown coordination
  display_sink.hpp      OpenCV window, overlay, keyboard handling
  fps_counter.hpp       rolling FPS
  latency_tracker.hpp   rolling and overall latency
src/                    implementations and main.cpp (argument parsing and wiring)
tests/                  test executables, plus a small CHECK-based test harness
assets/                 local sample videos (git-ignored)
```

## Manual checks

Some things need a real camera and a person at the keyboard:

1. Run `./build/visionflow`. The webcam opens, and the frame count and FPS update.
2. Press `q`. It prints the quit message and a summary, then exits with code 0 (check with
   `echo $?`).
3. Run it again and close the window instead. It should exit just as cleanly.
4. Run `./build/visionflow --simulate-work-ms 100`. `Drop` climbs while `Lat` stays steady, and
   the motion is choppy but current.
5. Run `./build/visionflow --overflow block --simulate-work-ms 100`. `Drop` stays at 0, `Lat`
   climbs, and if you wave your hand the video visibly lags behind.
