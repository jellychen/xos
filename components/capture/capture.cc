/**
 * @file capture.cc
 * @brief Validate capture requests and expose single-frame and recording helpers.
 */

#include "capture.h"
#include "backend.h"

#include "common/files/util.h"

namespace XOS::Capture {
namespace {

bool IsDisplay(Source source) {
    return source == Source::SCREEN || source == Source::WINDOW;
}

bool ValidPath(const std::filesystem::path& path) {
    return path.has_filename() && XOS::Common::IsValidFilePath(path);
}

Result<std::unique_ptr<Stream>> OpenSource(const Options& options, const std::atomic_bool* cancel) {
    switch (options.source_) {
        case Source::SCREEN:
        case Source::WINDOW:
        case Source::CAMERA:
        case Source::MICROPHONE:
            break;
        default:
            return Result<std::unique_ptr<Stream>>::Failure({ErrorCode::INVALID_ARGUMENT, "Unknown capture source"});
    }
    if (options.frames_per_second_ < 1 || options.frames_per_second_ > 120 ||
        options.id_.find('\0') != std::string::npos) {
        return Result<std::unique_ptr<Stream>>::Failure({ErrorCode::INVALID_ARGUMENT, "Invalid source ID or frame rate"});
    }
    if (options.open_timeout_ <= std::chrono::milliseconds::zero() || options.open_timeout_ > std::chrono::minutes{5}) {
        return Result<std::unique_ptr<Stream>>::Failure({ErrorCode::INVALID_ARGUMENT, "Expected a capture startup timeout up to five minutes"});
    }
    const Detail::OpenControl control{Clock::now() + options.open_timeout_, cancel};
    if (auto error = control.Interruption()) {
        return Result<std::unique_ptr<Stream>>::Failure(std::move(*error));
    }
    auto opened = Detail::OpenPlatform(options, control);
    if (auto error = control.Interruption()) {
        return Result<std::unique_ptr<Stream>>::Failure(std::move(*error));
    }
    return opened;
}

}  // namespace

Result<std::unique_ptr<Stream>> Open(const Options& options) {
    return OpenSource(options, nullptr);
}

Result<std::unique_ptr<Stream>> Open(const Options& options, const std::atomic_bool& cancel) {
    return OpenSource(options, &cancel);
}

Result<VideoFrame> Screenshot(const Options& options, std::chrono::milliseconds timeout) {
    if (!IsDisplay(options.source_) || timeout <= std::chrono::milliseconds::zero() ||
        timeout > std::chrono::minutes(5)) {
        return Result<VideoFrame>::Failure({ErrorCode::INVALID_ARGUMENT, "Expected a screen or window and a timeout up to five minutes"});
    }
    auto stream = Open(options);
    if (!stream) {
        return Result<VideoFrame>::Failure(std::move(stream).GetError());
    }
    auto sample = stream.GetValue()->Read(Clock::now() + timeout);
    if (!sample) {
        return Result<VideoFrame>::Failure(std::move(sample).GetError());
    }
    auto* frame = std::get_if<VideoFrame>(&sample.GetValue());
    if (!frame || !Detail::ValidFrame(*frame)) {
        return Result<VideoFrame>::Failure({ErrorCode::IO_ERROR, "The source did not produce a valid image"});
    }
    return Result<VideoFrame>::Success(std::move(*frame));
}

Result<void> SaveScreenshot(const std::filesystem::path& path, const Options& options,
    std::chrono::milliseconds timeout) {
    if (!ValidPath(path)) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT, "Invalid screenshot destination"});
    }
    auto frame = Screenshot(options, timeout);
    if (!frame) {
        return Result<void>::Failure(std::move(frame).GetError());
    }
    return Detail::WritePng(path, frame.GetValue());
}

Result<void> RecordWindow(const Options& options, const std::filesystem::path& path,
    const std::atomic_bool& stop) {
    if (options.source_ != Source::WINDOW || !ValidPath(path)) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT, "Expected a window source and a destination"});
    }
    if (stop.load(std::memory_order_relaxed)) {
        return Result<void>::Failure({ErrorCode::CANCELLED, "Recording cancelled before opening the window"});
    }
    auto stream = Open(options, stop);
    if (!stream) {
        return Result<void>::Failure(std::move(stream).GetError());
    }
    return Detail::Record(*stream.GetValue(), path, options.frames_per_second_, stop);
}

}  // namespace XOS::Capture
