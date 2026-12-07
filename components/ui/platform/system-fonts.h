/**
 * @file system-fonts.h
 * @brief Exposes the Skia manager for fonts installed in the host desktop.
 */

#ifndef NXR_UI_PLATFORM_SYSTEM_FONTS_H
#define NXR_UI_PLATFORM_SYSTEM_FONTS_H

#include "include/core/SkFontMgr.h"

namespace XOS::UI {

/**
 * @brief Obtain the desktop's default Skia font manager.
 * @return Shared Core Text, DirectWrite or Fontconfig manager.
 */
[[nodiscard]] sk_sp<SkFontMgr> GetSystemFontManager();

}

#endif
