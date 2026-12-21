/**
 * @file trace-platform.cc
 * @brief Host identification for Unix targets, mobile systems and portable builds.
 */

#include "../../trace-platform.h"

#if (                                                                                    \
    defined(__unix__) || defined(__unix) || defined(__ANDROID__) || defined(__OHOS__) || \
    defined(_AIX) || defined(__HAIKU__) || defined(__CYGWIN__)) &&                       \
    __has_include(<sys/utsname.h>)
#include <sys/utsname.h>
#define NXR_RENDER_TRACE_HAS_UNAME 1
#endif

namespace XOS::Nerion::Detail {

/**
 * @brief Read POSIX host identity and kernel release across supported Unix platforms.
 * @param capabilities Platform metadata to fill.
 */
void ReadTracePlatformIdentity(TraceCapabilities& capabilities) {
#if defined(NXR_RENDER_TRACE_HAS_UNAME)
    struct utsname system{};
    if (uname(&system) == 0) {
        capabilities.system_name_    = system.sysname;
        capabilities.system_version_ = system.release;
    }
#endif
#if defined(NXR_RENDER_TRACER_WEAR_OS)
    capabilities.system_name_ = "Wear OS";
#elif defined(__ANDROID__)
    capabilities.system_name_ = "Android";
#elif defined(__OHOS__) || defined(NXR_RENDER_PLATFORM_OHOS) || defined(OHOS_PLATFORM)
    capabilities.system_name_ = "HarmonyOS/OpenHarmony";
#elif defined(__CYGWIN__)
    capabilities.system_name_ = "Cygwin";
#elif defined(__DragonFly__)
    capabilities.system_name_ = "DragonFly BSD";
#elif defined(__FreeBSD__)
    capabilities.system_name_ = "FreeBSD";
#elif defined(__NetBSD__)
    capabilities.system_name_ = "NetBSD";
#elif defined(__OpenBSD__)
    capabilities.system_name_ = "OpenBSD";
#elif defined(__sun) || defined(__sun__)
    capabilities.system_name_ = "Solaris";
#elif defined(_AIX)
    capabilities.system_name_ = "AIX";
#elif defined(__HAIKU__)
    capabilities.system_name_ = "Haiku";
#elif defined(__BSD__) || defined(BSD)
    capabilities.system_name_ = "BSD";
#elif defined(__linux__)
    capabilities.system_name_ = "Linux";
#endif
    if (capabilities.system_name_.empty()) {
        capabilities.system_name_ = "Generic";
    }
}

}  // namespace XOS::Nerion::Detail
