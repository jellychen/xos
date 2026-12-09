/**
 * @file trace-platform.cc
 * @brief Host identification for Linux, Android, HarmonyOS and BSD-family platforms.
 */

#include "../../trace-platform.h"

#if defined(__unix__) || defined(__ANDROID__) || defined(__OHOS__)
#include <sys/utsname.h>
#endif

namespace XOS::Nerion::Detail {

/**
 * @brief Read POSIX host identity and kernel release across supported Unix platforms.
 * @param capabilities Platform metadata to fill.
 */
void ReadTracePlatformIdentity(TraceCapabilities& capabilities) {
#if defined(__unix__) || defined(__ANDROID__) || defined(__OHOS__)
    utsname system{};
    if (uname(&system) == 0) {
        capabilities.system_name_    = system.sysname;
        capabilities.system_version_ = system.release;
    }
#endif
#if defined(__ANDROID__)
    capabilities.system_name_ = "Android";
#elif defined(__OHOS__)
    capabilities.system_name_ = "HarmonyOS";
#elif defined(__linux__)
    capabilities.system_name_ = "Linux";
#endif
    if (capabilities.system_name_.empty()) {
        capabilities.system_name_ = "Unknown";
    }
}

}  // namespace XOS::Nerion::Detail
