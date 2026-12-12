/**
 * @file unsupported.cc
 * @brief Returns a typed result on platforms without a capture backend.
 */

#include "../capture.h"

namespace XOS::Capture {

Result<std::unique_ptr<Stream>> Open(const Options&) {
    return Result<std::unique_ptr<Stream>>::Failure({ErrorCode::UNSUPPORTED, "Capture is unavailable on this target"});
}

Result<std::unique_ptr<Stream>> Open(const Options& options, const std::atomic_bool&) {
    return Open(options);
}

Result<VideoFrame> Screenshot(const Options&, std::chrono::milliseconds) {
    return Result<VideoFrame>::Failure({ErrorCode::UNSUPPORTED, "Screen capture is unavailable on this target"});
}

}  // namespace XOS::Capture
