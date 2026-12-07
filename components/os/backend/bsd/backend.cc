/**
 * @file backend.cc
 * @brief Identifies BSD targets without a dedicated compiler platform macro.
 */

#include "../../system.h"

#if !defined(__FreeBSD__) && !defined(__NetBSD__) && !defined(__OpenBSD__) && \
    !defined(__DragonFly__)

namespace XOS::OS {

/**
 * @brief Report the generic BSD variant.
 * @return The generic BSD backend name.
 */
std::string_view GetBackend() noexcept {
    return "bsd";
}

}  // namespace XOS::OS

#endif
