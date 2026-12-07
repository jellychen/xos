/**
 * @file unsupported.cc
 * @brief Returns a typed result on platforms without a capture backend.
 */

#include "../backend.h"

namespace XOS::Capture::Detail {

Result<std::unique_ptr<Stream>> OpenPlatform(const Options&, const OpenControl&) {
    return Result<std::unique_ptr<Stream>>::Failure({ErrorCode::UNSUPPORTED, "Capture is unavailable on this target"});
}

}  // namespace XOS::Capture::Detail
