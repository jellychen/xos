/**
 * @file system-fonts.cc
 * @brief Loads desktop fonts through Fontconfig.
 */

#include "platform/system-fonts.h"

#include "include/ports/SkFontMgr_fontconfig.h"
#include "include/ports/SkFontScanner_FreeType.h"

namespace XOS::UI {

/**
 * @brief Share the host's installed fonts.
 * @return Cached Fontconfig font manager, or null if unavailable.
 */
sk_sp<SkFontMgr> GetSystemFontManager() {
    static const auto kManager = SkFontMgr_New_FontConfig(nullptr, SkFontScanner_Make_FreeType());
    return kManager;
}

}
