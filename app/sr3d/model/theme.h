/**
 * @file theme.h
 * @brief Resolve the application appearance without storing it in document history.
 */

#ifndef APP_SR3D_MODEL_THEME_H
#define APP_SR3D_MODEL_THEME_H

#include <array>
#include <string_view>

namespace XOS::Sr3d::Detail {

/**
 * @brief Stable ordering of the three choices in the appearance menu.
 */
enum class ThemeMode {
    /**
     * @brief Keep the light workspace independent of the desktop.
     */
    LIGHT,
    /**
     * @brief Keep the original dark workspace, including on first launch.
     */
    DARK,
    /**
     * @brief Track the native window appearance while the app is running.
     */
    SYSTEM,
};

/**
 * @brief Stable preference keys independent of the current language.
 */
inline constexpr std::array<std::string_view, 3> kThemeNames{"light", "dark", "system"};

/**
 * @brief Recover a persisted choice safely after a missing or damaged preference.
 * @param name Exact preference value, or empty on first launch.
 * @return The stored mode with dark as the fallback.
 */
[[nodiscard]] constexpr ThemeMode ParseTheme(std::string_view name) noexcept {
    for (std::size_t i = 0; i < kThemeNames.size(); ++i) {
        if (kThemeNames[i] == name) {
            return static_cast<ThemeMode>(i);
        }
    }
    return ThemeMode::DARK;
}

/**
 * @brief Resolve a fixed override or the live OS preference.
 * @param mode Application setting.
 * @param systemDark Current desktop darkness.
 * @return Whether to use the light palette.
 */
[[nodiscard]] constexpr bool UseLightTheme(ThemeMode mode, bool systemDark) noexcept {
    return mode == ThemeMode::LIGHT || (mode == ThemeMode::SYSTEM && !systemDark);
}

}

#endif
