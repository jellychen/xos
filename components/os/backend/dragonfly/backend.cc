/**
 * @file backend.cc
 * @brief Identifies the selected platform backend.
 */

#include "../../system.h"

#if defined(NXR_OS_EXPLICIT_BACKEND) || defined(__DragonFly__)

namespace XOS::OS {

/**
 * @brief Report the backend selected for this target.
 * @return Lowercase backend directory name.
 */
std::string_view GetBackend() noexcept {
    return "dragonfly";
}

}  // namespace XOS::OS

#endif
