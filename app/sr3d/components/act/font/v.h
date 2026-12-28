/**
 * @file v.h
 * @brief Declare the compact font window.
 */
#ifndef APP_SR3D_COMPONENTS_ACT_FONT_V_H
#define APP_SR3D_COMPONENTS_ACT_FONT_V_H

#include "../../module/base/base.h"

namespace XOS::Sr3d::Detail {

inline constexpr int kFontWindowWidth  = 268;
inline constexpr int kFontTitleHeight  = 36;
inline constexpr int kFrameInset       = 1;
inline constexpr int kSampleWidth      = kFontWindowWidth - 2 * (kFrameInset + kPanelGap);
inline constexpr int kSampleHeight     = 181;
inline constexpr int kFontFooterHeight = 46;
inline constexpr int kFontContentHeight =
    2 * kFrameInset + kFontTitleHeight + kSampleHeight + kPanelGap + 271 + kFontFooterHeight;

[[nodiscard]] Node BuildFontView(const Dispatch& send, UI::BackendKind backend);

}

#endif
