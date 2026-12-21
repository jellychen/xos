/**
 * @file trace-platform.cc
 * @brief Host identification shared by Apple's desktop, mobile, TV and spatial platforms.
 */

#include "../../trace-platform.h"

#include <TargetConditionals.h>
#include <sys/sysctl.h>
#include <sys/utsname.h>

namespace XOS::Nerion::Detail {

/**
 * @brief Identify the Apple platform and its product release.
 * @param capabilities Platform metadata to fill.
 */
void ReadTracePlatformIdentity(TraceCapabilities& capabilities) {
#if TARGET_OS_VISION
    capabilities.system_name_ = "visionOS";
#elif TARGET_OS_WATCH
    capabilities.system_name_ = "watchOS";
#elif TARGET_OS_TV
    capabilities.system_name_ = "tvOS";
#elif defined(NXR_RENDER_TRACER_IPADOS)
    capabilities.system_name_ = "iPadOS";
#elif TARGET_OS_IOS
    capabilities.system_name_ = "iOS";
#else
    capabilities.system_name_ = "macOS";
#endif
    char        product[64]{};
    std::size_t size = sizeof(product);
    if (sysctlbyname("kern.osproductversion", product, &size, nullptr, 0) == 0 && size > 0) {
        capabilities.system_version_ = product;
    } else {
        utsname system{};
        if (uname(&system) == 0) {
            capabilities.system_version_ = system.release;
        }
    }
}

}  // namespace XOS::Nerion::Detail
