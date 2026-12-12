/**
 * @file unsupported-encoding.cc
 * @brief Reject file output before opening devices on builds without encoders.
 */

#include "capture.h"

namespace XOS::Capture {

Result<void> SaveScreenshot(const std::filesystem::path&, const Options&, std::chrono::milliseconds) {
    return Result<void>::Failure({ErrorCode::UNSUPPORTED, "Screenshot encoding is unavailable on this target"});
}

Result<void> RecordWindow(const Options&, const std::filesystem::path&, const std::atomic_bool&) {
    return Result<void>::Failure({ErrorCode::UNSUPPORTED, "Window recording is unavailable on this target"});
}

}  // namespace XOS::Capture
