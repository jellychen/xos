/**
 * @file system-fonts.mm
 * @brief Loads desktop fonts through Core Text.
 */

#include "platform/system-fonts.h"

#include "include/ports/SkFontMgr_mac_ct.h"

namespace XOS::UI {

/**
 * @brief Share the host's installed fonts.
 * @return Cached Core Text font manager, or null if unavailable.
 */
sk_sp<SkFontMgr> GetSystemFontManager() {
    static const auto kManager = SkFontMgr_New_CoreText(nullptr);
    return kManager;
}

}
