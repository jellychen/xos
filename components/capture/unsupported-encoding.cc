/**
 * @file unsupported-encoding.cc
 * @brief File output for targets that cannot capture video.
 */

#include "backend.h"

namespace XOS::Capture::Detail {

Result<void> WritePng(const std::filesystem::path&, const VideoFrame&) {
    return Result<void>::Failure({ErrorCode::UNSUPPORTED, "Screenshot encoding is unavailable on this target"});
}

Result<void> Record(Stream&, const std::filesystem::path&, int, const std::atomic_bool&) {
    return Result<void>::Failure({ErrorCode::UNSUPPORTED, "Window recording is unavailable on this target"});
}

}  // namespace XOS::Capture::Detail
