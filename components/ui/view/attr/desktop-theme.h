/**
 * @file desktop-theme.h
 * @brief Defines an optional, consistent theme for desktop controls.
 */

#ifndef NXR_UI_VIEW_ATTR_DESKTOP_THEME_H
#define NXR_UI_VIEW_ATTR_DESKTOP_THEME_H

#include "theme.h"
#include "../../backend/window-appearance.h"

namespace XOS::UI {

/**
 * @brief Selects the semantic palette and control styling installed by the desktop theme.
 */
enum class DesktopThemePreset {
    /**
     * @brief Neutral desktop controls with the current system accent.
     */
    SYSTEM,

    /**
     * @brief Compact editor controls with neutral surfaces and restrained emphasis.
     */
    WORKBENCH,
};

/**
 * @brief Resolve an accent for small marks drawn on neutral backgrounds.
 * @param appearance Current desktop palette preferences.
 * @return Legible small-control tint.
 */
[[nodiscard]] SkColor GetDesktopMarkColor(WindowAppearance appearance) noexcept;

/**
 * @brief Retain the system accent hue and darken it only as needed for white captions.
 * @param accent Accent.
 * @return The current desktop white caption fill.
 */
[[nodiscard]] SkColor GetDesktopWhiteCaptionFill(SkColor accent);

/**
 * @brief Install shared control styles and semantic colors into an existing theme.
 * @param theme Theme receiving built-in defaults. Application styles can be added afterward.
 * @param appearance Starting desktop appearance.
 * @param preset Built-in control and palette variant.
 */
void InstallDesktopTheme(
    Theme&             theme,
    WindowAppearance   appearance = {},
    DesktopThemePreset preset     = DesktopThemePreset::SYSTEM);

/**
 * @brief Update the desktop palette while preserving styles and application resources.
 * @param theme Theme previously initialized with the desktop styles.
 * @param appearance Current light, dark, contrast and tint preferences.
 * @param preset The same variant used to install the theme.
 */
void UpdateDesktopColors(
    Theme&             theme,
    WindowAppearance   appearance,
    DesktopThemePreset preset = DesktopThemePreset::SYSTEM);

}

#endif
