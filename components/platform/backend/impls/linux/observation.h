/**
 * @file observation.h
 * @brief Declares Linux event sources used by the portable status backend.
 */

#ifndef NXR_PLATFORM_BACKEND_LINUX_OBSERVATION_H
#define NXR_PLATFORM_BACKEND_LINUX_OBSERVATION_H

#include "../../status-internal.h"

namespace XOS::Platform::Internal {

/**
 * @brief Checks support for the X11 global pointer reader.
 * @return False on Wayland or when the necessary XCB symbols are missing.
 */
bool HasLinuxPointerSupport();

/**
 * @brief Resolves the user’s XDG trash files directory.
 * @return An absolute directory path or an empty path when the base is unknown.
 */
std::filesystem::path LinuxTrashFiles();
/**
 * @brief Estimates Linux event availability from local providers.
 * @param topic Status topic to observe.
 * @return Expected source before registration.
 */
ObservationSource LinuxObservationSource(StatusTopic topic);
/**
 * @brief Selects and starts local Linux notification sources.
 * @param topic Status topic to observe.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveLinuxStatus(StatusTopic topic, SignalStatus signal);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_LINUX_OBSERVATION_H
