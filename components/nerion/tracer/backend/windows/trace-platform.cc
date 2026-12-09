/**
 * @file trace-platform.cc
 * @brief Windows host identification shared by MSVC and MinGW.
 */

#include "../../trace-platform.h"

#include <windows.h>

namespace XOS::Nerion::Detail {

/**
 * @brief Read the Windows product build without requiring host manifest version declarations.
 * @param capabilities Platform metadata to fill.
 */
void ReadTracePlatformIdentity(TraceCapabilities& capabilities) {
    capabilities.system_name_ = "Windows";
    const auto module         = GetModuleHandleW(L"ntdll.dll");
    using ReadVersion         = LONG(WINAPI*)(OSVERSIONINFOW*);
    const auto read =
        module ? reinterpret_cast<ReadVersion>(GetProcAddress(module, "RtlGetVersion")) : nullptr;
    OSVERSIONINFOW version{};
    version.dwOSVersionInfoSize = sizeof(version);
    if (read && read(&version) == 0) {
        capabilities.system_version_ = std::to_string(version.dwMajorVersion) + "." +
                                       std::to_string(version.dwMinorVersion) + "." +
                                       std::to_string(version.dwBuildNumber);
    }
}

}  // namespace XOS::Nerion::Detail
