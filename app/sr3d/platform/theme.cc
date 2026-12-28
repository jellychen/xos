/**
 * @file theme.cc
 * @brief Share the same bounded preference format across the three desktop backends.
 */

#include "theme.h"
#include "common/files/util.h"
#include <cstdlib>

namespace XOS::Sr3d::Detail {

/**
 * @brief Choose the native configuration root without falling back to the working directory.
 * @return Absolute per-user preference path or an empty path.
 */
std::filesystem::path ThemePath() {
    std::filesystem::path root;
#if defined(_WIN32)
    /*
     * Keep the profile path in its native encoding.
     */
    if (const auto* roaming = _wgetenv(L"APPDATA")) {
        root = roaming;
    }
#else
#if !defined(__APPLE__)
    if (const auto* config = std::getenv("XDG_CONFIG_HOME")) {
        root = config;
    }
#endif
    if (!root.is_absolute()) {
        const auto* home = std::getenv("HOME");
        if (!home || !std::filesystem::path(home).is_absolute()) {
            return {};
        }
#if defined(__APPLE__)
        root = std::filesystem::path(home) / "Library" / "Application Support";
#else
        root = std::filesystem::path(home) / ".config";
#endif
    }
#endif
    return root.is_absolute() ? root / "Sr3D" / "theme" : std::filesystem::path{};
}

/**
 * @brief Treat missing, unreadable and oversized preferences as first launch.
 * @param path Per-user file.
 * @return Parsed preference, defaulting to dark.
 */
ThemeMode ReadTheme(const std::filesystem::path& path) {
    if (!path.empty()) {
        const auto bytes = Common::ReadFile(path, 16);
        if (bytes && !bytes.GetValue().empty()) {
            const auto& data = bytes.GetValue();
            return ParseTheme({reinterpret_cast<const char*>(data.data()), data.size()});
        }
    }
    return ThemeMode::DARK;
}

/**
 * @brief Keep the previous setting intact if the platform rejects the write.
 * @param path Per-user file.
 * @param mode Validated selection.
 * @return Whether the replacement succeeded.
 */
bool SaveTheme(const std::filesystem::path& path, ThemeMode mode) {
    const auto index = static_cast<std::size_t>(mode);
    if (path.empty() || index >= kThemeNames.size()) {
        return false;
    }

    /*
     * Do not create preferences until the first explicit change.
     */
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    const auto value = kThemeNames[index];
    return !error && Common::WriteFileAtomically(
                         path, {reinterpret_cast<const std::uint8_t*>(value.data()), value.size()});
}

}
