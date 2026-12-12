/**
 * @file backend.h
 * @brief Interfaces shared by the capture backends and file encoders.
 */

#ifndef NXR_COMPONENTS_CAPTURE_DETAIL_BACKEND_H
#define NXR_COMPONENTS_CAPTURE_DETAIL_BACKEND_H

#include "capture.h"

#include <algorithm>
#include <optional>
#include <thread>

namespace XOS::Capture::Detail {

/** Limit per-frame memory even when the source or device reports invalid dimensions. */
inline constexpr int kMaxVideoDimension = 16384;
inline constexpr std::size_t kMaxVideoPixels = 64 * 1024 * 1024;

[[nodiscard]] inline bool ValidDimensions(int width, int height) noexcept {
    return width > 0 && height > 0 && width <= kMaxVideoDimension && height <= kMaxVideoDimension &&
           static_cast<std::size_t>(width) * height <= kMaxVideoPixels;
}

[[nodiscard]] inline bool ValidFrame(const VideoFrame& frame) noexcept {
    return ValidDimensions(frame.width_, frame.height_) &&
           frame.bgra_.size() == static_cast<std::size_t>(frame.width_) * frame.height_ * 4;
}

// Keep the public size tightly packed. A recording can then extend the vector
// into its own padding without allocating and copying another frame.
inline constexpr std::size_t kPixelPadding = 64;

[[nodiscard]] inline VideoFrame AllocateFrame(int width, int height) {
    const auto bytes = static_cast<std::size_t>(width) * height * 4;
    VideoFrame frame{width, height, Clock::now(), {}};
    frame.bgra_.reserve(bytes + kPixelPadding);
    frame.bgra_.resize(bytes);
    return frame;
}

/** Wait for the next paced frame without subtracting an expired or sentinel time point. */
[[nodiscard]] inline bool WaitForFrame(Clock::time_point next, Clock::time_point deadline) {
    const auto now = Clock::now();
    if (deadline <= now) {
        return false;
    }
    if (next > now) {
        std::this_thread::sleep_until(std::min(next, deadline));
    }
    return next < deadline && Clock::now() < deadline;
}

/** A startup deadline and optional cancellation flag, borrowed only while opening. */
struct OpenControl {
    Clock::time_point deadline_;
    const std::atomic_bool* cancel_;

    [[nodiscard]] std::optional<Error> Interruption() const {
        if (cancel_ && cancel_->load(std::memory_order_relaxed)) {
            return Error{ErrorCode::CANCELLED, "Capture startup was cancelled"};
        }
        if (Clock::now() >= deadline_) {
            return Error{ErrorCode::TIMEOUT, "Capture startup timed out"};
        }
        return std::nullopt;
    }
};

[[nodiscard]] Result<std::unique_ptr<Stream>> OpenPlatform(const Options& options, const OpenControl& control);
[[nodiscard]] Result<void> WritePng(const std::filesystem::path& path, const VideoFrame& frame);
[[nodiscard]] Result<void> Record(Stream& stream, const std::filesystem::path& path,
    int frameRate, const std::atomic_bool& stop);

}  // namespace XOS::Capture::Detail

#endif  // NXR_COMPONENTS_CAPTURE_DETAIL_BACKEND_H
