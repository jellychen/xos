/**
 * @file system-fonts.cc
 * @brief Loads desktop fonts through DirectWrite.
 */

#include "platform/system-fonts.h"

#include "include/ports/SkTypeface_win.h"

namespace XOS::UI {

/**
 * @brief Share the host's installed fonts.
 * @return Cached DirectWrite font manager, or null if unavailable.
 */
sk_sp<SkFontMgr> GetSystemFontManager() {
    static const auto kManager = SkFontMgr_New_DirectWrite();
    return kManager;
}

}
