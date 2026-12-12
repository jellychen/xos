/**
 * @file system-support.cc
 * @brief Reports the dynamic loading capabilities available on the current system.
 */

#include "system-support.h"

#if defined(__APPLE__) && !defined(XOS_DLL_NO_NATIVE_LOADER) && \
    !defined(XOS_DLL_NO_EXPORT_ENUMERATION)
#include "backend/darwin-image.h"
#endif

namespace XOS::Dll {

/**
 * @brief Check for a compiled loader without probing any library or its export metadata.
 * @return Whether a native load can be attempted.
 */
bool SupportsDynamicLoading() noexcept {
#ifdef XOS_DLL_NO_NATIVE_LOADER
    return false;
#else
    return true;
#endif
}

/**
 * @brief Report the current system and build's dynamic loading support.
 * @details The native loader and the ability to enumerate exports are assessed separately.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_DLL_NO_NATIVE_LOADER)
    return SystemSupport::UNSUPPORTED;
#elif defined(XOS_DLL_NO_EXPORT_ENUMERATION)
    return SystemSupport::PARTIALLY_SUPPORTED;
#elif defined(__APPLE__)
#if __has_include(<mach-o/utils.h>)
    if (__builtin_available(macOS 13.0, iOS 16.0, tvOS 16.0, watchOS 8.0, visionOS 1.0, *)) {
        return Detail::HasDyldPathOverrides() ? SystemSupport::PARTIALLY_SUPPORTED
                                              : SystemSupport::SUPPORTED;
    }
#endif
    return SystemSupport::PARTIALLY_SUPPORTED;
#else
    return SystemSupport::SUPPORTED;
#endif
}

}  // namespace XOS::Dll
