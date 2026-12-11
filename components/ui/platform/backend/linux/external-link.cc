/**
 * @file external-link.cc
 * @brief Opens desktop links using the Linux session's default applications.
 */

#include "platform/external-link.h"

#if defined(NXR_UI_LINUX_GIO)
#include <gio/gio.h>
#else
#include "common/files/shutil/shutil.h"
#include "common/process/process.h"
#endif

namespace XOS::UI::Detail {

/**
 * @brief Submit a URI through GIO or the XDG desktop helper on minimal builds.
 * @param uri UTF-8 web or mail destination.
 * @return True when GIO accepts the request or the XDG helper starts.
 */
bool OpenExternalLink(const std::string& uri) {
#if defined(NXR_UI_LINUX_GIO)
    return g_app_info_launch_default_for_uri(uri.c_str(), nullptr, nullptr) != FALSE;
#else
    const auto             opener = Common::Shutil::Which("xdg-open");
    const std::string_view arguments[]{uri};
    return opener && static_cast<bool>(Common::Process::Launch(*opener, arguments));
#endif
}

}
