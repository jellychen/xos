/**
 * @file external-link.h
 * @brief Declares desktop dispatch to the default handler for an external link.
 */

#ifndef NXR_UI_PLATFORM_EXTERNAL_LINK_H
#define NXR_UI_PLATFORM_EXTERNAL_LINK_H

#include <string>

namespace XOS::UI::Detail {

/**
 * @brief Submit a validated URI to the desktop's browser or email client.
 * @param uri Owned-by-caller, null-terminated HTTP, HTTPS or mailto destination.
 * @return True when the desktop accepts the request or starts its dispatch helper.
 */
[[nodiscard]] bool OpenExternalLink(const std::string& uri);

}

#endif
