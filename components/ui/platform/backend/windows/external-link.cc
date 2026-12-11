/**
 * @file external-link.cc
 * @brief Opens desktop links using the Windows Shell's registered URI handlers.
 */

#include "platform/external-link.h"

#include "platform/unicode.h"

#include <windows.h>
#include <shellapi.h>

namespace XOS::UI::Detail {

/**
 * @brief Ask the Windows Shell to open a link without displaying a Shell error dialog.
 * @param uri UTF-8 web or mail destination.
 * @return True when the Shell accepts the request.
 */
bool OpenExternalLink(const std::string& uri) {
    const auto         utf16 = ToUtf16(uri);
    const std::wstring address(utf16.begin(), utf16.end());
    SHELLEXECUTEINFOW  request{};
    request.cbSize = sizeof(request);
    request.fMask  = SEE_MASK_FLAG_NO_UI;
    request.lpFile = address.c_str();
    request.nShow  = SW_SHOWNORMAL;
    return ShellExecuteExW(&request) != FALSE;
}

}
