/**
 * @file kernel.h
 * @brief Translates native kernel identifiers without relying on the build host.
 */

#ifndef NXR_PLATFORM_BACKEND_GENERIC_KERNEL_H
#define NXR_PLATFORM_BACKEND_GENERIC_KERNEL_H

#include "../../system/backend-kind.h"

#include <string_view>
#include <utility>

namespace XOS::Platform::Internal {

/**
 * @brief Resolves a kernel name returned by uname on a portable target.
 * @param name Kernel name without the separate release field.
 * @return Specific operating system or the portable fallback.
 */
[[nodiscard]] constexpr OperatingSystem IdentifyKernel(std::string_view name) noexcept {
    /*
     * Cygwin embeds the host version in sysname. Keep the delimiter so that an unrelated
     * kernel containing the same letters cannot enable the Cygwin profile.
     */
    if (name.starts_with("CYGWIN_NT-") || name.starts_with("CYGWIN_NT/")) {
        return OperatingSystem::CYGWIN_OS;
    }
    constexpr std::pair<std::string_view, OperatingSystem> kKernels[] = {
        {        "Linux",         OperatingSystem::LINUX},
        {      "FreeBSD",       OperatingSystem::FREEBSD},
        {      "OpenBSD",       OperatingSystem::OPENBSD},
        {       "NetBSD",        OperatingSystem::NETBSD},
        {    "DragonFly", OperatingSystem::DRAGONFLY_BSD},
        {"DragonFly BSD", OperatingSystem::DRAGONFLY_BSD},
        {          "BSD",        OperatingSystem::BSD_OS},
        {       "4.4BSD",        OperatingSystem::BSD_OS},
        {        "SunOS",         OperatingSystem::SUNOS},
        {      "Solaris",       OperatingSystem::SOLARIS},
        {          "AIX",           OperatingSystem::AIX},
        {        "Haiku",         OperatingSystem::HAIKU},
        {       "Cygwin",     OperatingSystem::CYGWIN_OS},
        {          "QNX",           OperatingSystem::QNX},
    };
    for (const auto& [kernel, system] : kKernels) {
        if (name == kernel) {
            return system;
        }
    }
    return OperatingSystem::GENERIC;
}

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_GENERIC_KERNEL_H
