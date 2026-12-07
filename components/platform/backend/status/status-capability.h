/**
 * @file status-capability.h
 * @brief Reports current access and the expected observation source.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_STATUS_CAPABILITY_H
#define NXR_PLATFORM_BACKEND_STATUS_STATUS_CAPABILITY_H

#include "../result.h"
#include "status-kind.h"

#include <optional>

namespace XOS::Platform {

/**
 * @brief Reports current access and the expected observation source.
 */
struct StatusCapability {
    /**
     * @brief Whether the requested operation is usable.
     */
    Availability availability_;
    /**
     * @brief Preferred source for subscriptions, if the topic can be observed.
     */
    std::optional<ObservationSource> observation_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_STATUS_CAPABILITY_H
