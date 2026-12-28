/**
 * @file assets.h
 * @brief Declares the asset and localization boundary for one UI thread.
 */

#ifndef APP_SR3D_COMPONENTS_RES_ASSETS_H
#define APP_SR3D_COMPONENTS_RES_ASSETS_H

#include "include/core/SkColor.h"
#include "include/core/SkImage.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace XOS::Sr3d::Detail {

/**
 * @brief Resolve packaged data beside this executable, independent of the working directory.
 * @return Absolute asset directory, or an empty path on failure.
 */
[[nodiscard]] std::filesystem::path FindAssets();

/**
 * @brief Select an installed translation from native language preferences.
 * @return Supported language tag, defaulting to English.
 */
[[nodiscard]] std::string GetSystemLanguage();

/**
 * @brief Activate one translation before constructing labels.
 * @param locale Supported locale tag.
 * @return True if all four catalogs were loaded successfully.
 */
[[nodiscard]] bool SetLanguage(std::string_view locale);

/**
 * @brief Resolve a string ID prefixed with @ or pass through numeric and file literals.
 * @param key UTF-8 resource identifier or literal.
 * @return Owned display text.
 */
[[nodiscard]] std::string Translate(std::string_view key);

/**
 * @brief Resolve a vector glyph with the requested foreground ink.
 * @param name Relative icon stem.
 * @param color Opaque sRGB foreground.
 * @return Independent UTF-8 SVG source or empty on failure.
 */
[[nodiscard]] std::string LoadIconSource(std::string_view name, SkColor color);

/**
 * @brief Share an immutable decoded layer across paired views and layout rebuilds.
 * @param name Relative scene stem.
 * @return Retained image, or null if absent or malformed.
 */
[[nodiscard]] sk_sp<SkImage> LoadLayer(std::string_view name);

/** @brief Read a sculpt material thumbnail from the same asset as the renderer. */
[[nodiscard]] sk_sp<SkImage> LoadMatcap(int index);

}

#endif
