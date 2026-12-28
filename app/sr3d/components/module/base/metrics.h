/**
 * @file metrics.h
 * @brief Share desktop typography and panel geometry in logical points across backends.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_BASE_METRICS_H
#define APP_SR3D_COMPONENTS_MODULE_BASE_METRICS_H

namespace XOS::Sr3d::Detail {

/**
 * @brief Desktop type scale. The native UI applies the display scale at draw time.
 */
inline constexpr float kCaptionSize     = 11;
inline constexpr float kBodySize        = 12;
inline constexpr float kHeadingSize     = 13;
inline constexpr float kDialogTitleSize = 14;
inline constexpr float kDisplaySize     = 16;

/**
 * @brief Keep native chrome, overlays, pointer targets and render clips on the same grid.
 */
inline constexpr float kTabHeight       = 43;
inline constexpr float kTabActionSize   = 28;
inline constexpr float kTabActionGap    = 8;
inline constexpr float kTabActionPitch  = kTabActionSize + kTabActionGap;
inline constexpr float kTabActionCount  = 4;

/**
 * @brief Align the theme and language menus with the actual trailing edges of the buttons.
 * @param client Whether desktop controls occupy the trailing strip.
 * @param following Number of buttons following the requested action.
 * @return Logical inset from the right-hand edge.
 */
[[nodiscard]] constexpr float TabActionRight(bool client, int following) noexcept {
    return (client ? 120.f : 12.f) + kTabActionPitch * following;
}

/**
 * @brief Workspace and inspector sizes in logical points.
 */
inline constexpr float kMenuBarHeight   = 45;
inline constexpr float kTitleHeight     = kTabHeight + kMenuBarHeight + 3.5f;
inline constexpr float kStatusHeight    = 28;
inline constexpr float kPanelRadius     = 8;
inline constexpr float kPanelGap        = 4;
inline constexpr float kPanelInset      = 14;
inline constexpr float kSectionHeight   = 36;
inline constexpr float kGizmoSize       = 92;
inline constexpr float kCanvasInset     = 16;
inline constexpr float kToolbarHeight   = 38;
inline constexpr float kNavigationWidth = 400;
inline constexpr float kSceneRowHeight  = 28;
inline constexpr float kSceneRootHeight = 28;
inline constexpr float kSceneInset      = 8;

}

#endif
