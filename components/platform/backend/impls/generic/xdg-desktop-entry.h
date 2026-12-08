/**
 * @file xdg-desktop-entry.h
 * @brief Encodes fields shared by freedesktop launcher entries.
 */

#ifndef NXR_PLATFORM_BACKEND_GENERIC_XDG_DESKTOP_ENTRY_H
#define NXR_PLATFORM_BACKEND_GENERIC_XDG_DESKTOP_ENTRY_H

#include <filesystem>
#include <string>

namespace XOS::Platform::Internal {

/**
 * @brief Serializes one absolute executable path as a freedesktop Exec value.
 * @param executable Validated path with no control characters or equals signs.
 * @return Command field containing one quoted argument with literal field escapes.
 */
inline std::string DesktopExec(const std::filesystem::path& executable) {
    std::string escaped = "\"";
    for (const char c : executable.native()) {
        // Desktop-entry string decoding runs before command argument unquoting.
        switch (c) {
        case '\\': escaped += "\\\\\\\\"; break;
        case '"':  escaped += "\\\\\""; break;
        case '$':  escaped += "\\\\$"; break;
        case '`':  escaped += "\\\\`"; break;
        case '%':  escaped += "%%"; break;
        default:   escaped += c; break;
        }
    }
    escaped += '"';
    return escaped;
}

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_GENERIC_XDG_DESKTOP_ENTRY_H
