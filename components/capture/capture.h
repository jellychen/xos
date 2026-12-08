/**
 * @file capture.h
 * @brief Capture screens, windows, cameras, and microphones.
 */

#ifndef NXR_COMPONENTS_CAPTURE_CAPTURE_H
#define NXR_COMPONENTS_CAPTURE_CAPTURE_H

#include "system-support.h"
#include "common/types/result.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace XOS::Capture {

/** The input selected by the caller. Values are shared with the Android bridge. */
enum class Source { SCREEN = 0, WINDOW = 1, CAMERA = 2, MICROPHONE = 3 };

/** Origin of an unsuccessful capture operation. */
enum class ErrorCode {
    UNSUPPORTED,       ///< The target OS, session, or build lacks this capability.
    INVALID_ARGUMENT,  ///< Source options or destination are invalid.
    PERMISSION_DENIED, ///< The OS or user did not grant access.
    UNAVAILABLE,       ///< No matching device or window, or the source became unavailable.
    TIMEOUT,           ///< The read deadline expired. The stream can still be read.
    CANCELLED,         ///< An operation was cancelled before it produced any output.
    IO_ERROR,          ///< Capture, encoding, or writing failed.
};

/** A failure with a platform-independent category and an explanatory message. */
struct Error {
    ErrorCode code_;
    std::string message_;
};

template <class T>
using Result = XOS::Common::Result<T, Error>;

using Clock = std::chrono::steady_clock;

/** Selects a source and its desired video rate. */
struct Options {
    Source source_ = Source::SCREEN;
    std::string id_;  ///< Source selector. An empty ID uses the platform default where available.
    int frames_per_second_ = 30;  ///< Desired video cadence. Valid range is 1–120 FPS.
    std::chrono::milliseconds open_timeout_ = std::chrono::seconds{90};  ///< Includes the system picker.
};

/** An owned, top-down image with width * 4 bytes per row and opaque BGRA pixels. */
struct VideoFrame {
    int width_ = 0;
    int height_ = 0;
    Clock::time_point timestamp_;
    std::vector<std::uint8_t> bgra_;
};

/** Owned interleaved float PCM in [-1, 1], at the stated sample rate and channel count. */
struct AudioBlock {
    int sample_rate_ = 0;
    int channels_ = 0;
    Clock::time_point timestamp_;
    std::vector<float> samples_;
};

using Sample = std::variant<VideoFrame, AudioBlock>;

/** An owning capture handle. Read and destroy it on the thread that opened it. */
class Stream {
public:
    virtual ~Stream() = default;

    /** Wait until the next sample arrives, the source fails, or the deadline passes. */
    [[nodiscard]] virtual Result<Sample> Read(Clock::time_point deadline) = 0;
};

/** Open a capture source on a worker thread. The OS may show a system picker or permission prompt. */
[[nodiscard]] Result<std::unique_ptr<Stream>> Open(const Options& options);

/**
 * @brief Open a source and observe cancel during startup. Keep cancel alive until Open returns.
 * @details Picker and application waits are interruptible. Some native setup calls can only
 * observe cancellation after returning. A cancelled startup does not return a stream.
 */
[[nodiscard]] Result<std::unique_ptr<Stream>> Open(const Options& options, const std::atomic_bool& cancel);

/** Capture one screen or window frame. Timeout measures the wait after opening the source. */
[[nodiscard]] Result<VideoFrame> Screenshot(
    const Options& options = {}, std::chrono::milliseconds timeout = std::chrono::seconds{5});

/** Save a screen or window frame as PNG, publishing it only on success. */
[[nodiscard]] Result<void> SaveScreenshot(const std::filesystem::path& path,
    const Options& options = {}, std::chrono::milliseconds timeout = std::chrono::seconds{5});

/**
 * @brief Record one window as a video-only MP4 on the calling worker thread.
 * @details To stop and publish the recording, set the stop flag from another thread. On failure the
 * existing destination is preserved. Requires a WINDOW source.
 */
[[nodiscard]] Result<void> RecordWindow(const Options& options,
    const std::filesystem::path& path, const std::atomic_bool& stop);

}  // namespace XOS::Capture

#endif  // NXR_COMPONENTS_CAPTURE_CAPTURE_H
