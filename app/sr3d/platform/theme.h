/**
 * @file theme.h
 * @brief Persist the application appearance separately from user documents.
 */

#ifndef APP_SR3D_PLATFORM_THEME_H
#define APP_SR3D_PLATFORM_THEME_H

#include "app/sr3d/model/theme.h"
#include <filesystem>

namespace XOS::Sr3d::Detail {

/**
 * @brief Locate the native per-user preferences directory.
 * @return Absolute file name or an empty path without a usable home directory.
 */
[[nodiscard]] std::filesystem::path ThemePath();

/**
 * @brief Read only the small text preference.
 * @param path Per-user file, empty when the platform cannot supply a directory.
 * @return Saved choice or the dark default.
 */
[[nodiscard]] ThemeMode ReadTheme(const std::filesystem::path& path);

/**
 * @brief Replace a valid preference atomically.
 * @param path Per-user destination.
 * @param mode Explicit user selection.
 * @return Whether the preference was durably written.
 */
[[nodiscard]] bool SaveTheme(const std::filesystem::path& path, ThemeMode mode);

}

#endif
