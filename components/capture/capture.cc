/**
 * @file capture.cc
 * @brief Validate capture requests and expose live streams and single frames.
 */

#include "capture.h"
#include "backend.h"

namespace XOS::Capture {
namespace {

bool IsDisplay(Source source) {
    return source == Source::SCREEN || source == Source::WINDOW;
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

}  // namespace XOS::Capture
