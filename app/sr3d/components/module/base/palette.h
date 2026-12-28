/**
 * @file palette.h
 * @brief Semantic colors for native declarations and custom Skia painting.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_BASE_PALETTE_H
#define APP_SR3D_COMPONENTS_MODULE_BASE_PALETTE_H

#include "app/sr3d/model/theme.h"
#include "include/core/SkColor.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Application UI colors. Scene lighting, textures and exported pixels are independent.
 */
struct Palette {
    /**
     * @brief Stored user choice and its effective appearance on the desktop.
     */
    ThemeMode mode_  = ThemeMode::DARK;
    bool      light_ = false;

    /**
     * @brief Window surround, panels, inputs, primary and secondary ink and accent text.
     */
    std::string_view chrome_ = "#111112", panel_ = "#222224", field_ = "#313134";
    std::string_view text_ = "#ededee", muted_ = "#b4b5bc", accent_ = "#aacfff";

    /**
     * @brief Filled actions and row selection, with independently readable ink.
     */
    std::string_view blue_ = "#2973d6", hover_ = "#3581e3", pressed_ = "#2268c8";
    std::string_view selection_ = "#2973d6", row_hover_ = "#2973d6";

    /**
     * @brief Solid colors for retained views, tinted SVGs and native chrome.
     */
    SkColor glyph_ = SK_ColorWHITE, frame_ = 0xff111112;
};

/**
 * @brief Keep palette resolution on the UI thread, independent of render workers.
 * @return Mutable storage used only by the desktop appearance coordinator.
 */
inline Palette& CurrentPalette() noexcept {
    static thread_local Palette colors;
    return colors;
}

/**
 * @brief Resolve a selection before composing any attached view.
 * @param mode User preference, shared across documents and windows.
 * @param systemDark Most recent native appearance.
 * @return Whether any UI, including just a menu indicator, needs refreshing.
 */
inline bool ApplyPalette(ThemeMode mode, bool systemDark) noexcept {
    auto&      current = CurrentPalette();
    const bool light   = UseLightTheme(mode, systemDark);
    if (current.mode_ == mode && current.light_ == light) {
        return false;
    }

    /*
     * The active white tab merges with its toolbar. Dark strokes on pale blue
     * identify selected rows, while solid primary actions always use white ink.
     */
    current = light ? Palette{mode, true, "#e4e6ea", "#ffffff", "#eef0f3",
                              "#202329", "#545b66", "#175eb0",
                              "#1964c6", "#155bb8", "#114f9d",
                              "#d7e8ff", "#e9f2ff", 0xff282d35, 0xffe4e6ea}
                    : Palette{mode};
    return true;
}

/**
 * @brief Select a pair of specialized surface colors at composition time.
 * @param dark Original dark value.
 * @param light Matched value on light surfaces.
 * @return Borrowed color literal.
 */
[[nodiscard]] inline std::string_view Tone(std::string_view dark, std::string_view light) noexcept {
    return CurrentPalette().light_ ? light : dark;
}

/**
 * @brief Select a paint color for a native canvas.
 * @param dark ARGB on the original workspace.
 * @param light ARGB on the light workspace.
 * @return The current paint color.
 */
[[nodiscard]] inline SkColor PaintTone(SkColor dark, SkColor light) noexcept {
    return CurrentPalette().light_ ? light : dark;
}

/**
 * @brief Keep the palette in one per-thread store and its aliases local to each translation unit.
 *
 * Darwin emits duplicate initialization symbols for inline thread-local references.
 */
static thread_local const auto& kChrome      = CurrentPalette().chrome_;
static thread_local const auto& kPanel       = CurrentPalette().panel_;
static thread_local const auto& kField       = CurrentPalette().field_;
static thread_local const auto& kText        = CurrentPalette().text_;
static thread_local const auto& kMuted       = CurrentPalette().muted_;
static thread_local const auto& kAccent      = CurrentPalette().accent_;
static thread_local const auto& kBlue        = CurrentPalette().blue_;
static thread_local const auto& kBlueHover   = CurrentPalette().hover_;
static thread_local const auto& kBluePressed = CurrentPalette().pressed_;
static thread_local const auto& kSelected    = CurrentPalette().selection_;
static thread_local const auto& kRowHover    = CurrentPalette().row_hover_;

/**
 * @brief Native control fill constants shared with the timeline renderer.
 */
inline constexpr SkColor kBlueFill        = 0xff2973d6;
inline constexpr SkColor kBlueHoverFill   = 0xff3581e3;
inline constexpr SkColor kBluePressedFill = 0xff2268c8;

}

#endif
