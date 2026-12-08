/**
 * @file backend.cc
 * @brief Provides explicit diagnostics for targets without a native sensor API.
 */

#include "../platform.h"

namespace XOS::Sensors::Detail {

/**
 * @brief Reports that no hardware provider was built.
 * @return UNSUPPORTED_PLATFORM.
 */
Result<std::vector<SensorInfo>> DiscoverPlatform() {
    return Result<std::vector<SensorInfo>>::Failure({ErrorCode::UNSUPPORTED_PLATFORM});
}

/**
 * @brief Rejects opens for a target without a hardware provider.
 * @param info Requested sensor descriptor.
 * @param options Requested configuration.
 * @return UNSUPPORTED_PLATFORM.
 */
Result<std::unique_ptr<Reader>> OpenPlatform(
    [[maybe_unused]] const SensorInfo& info,
    [[maybe_unused]] const Options&    options) {
    return Result<std::unique_ptr<Reader>>::Failure({ErrorCode::UNSUPPORTED_PLATFORM});
}

}  // namespace XOS::Sensors::Detail
