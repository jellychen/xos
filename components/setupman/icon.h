/**
 * @file icon.h
 * @brief Declares shared native icon preparation from a PNG source.
 */

#ifndef XOS_SETUPMAN_ICON_H
#define XOS_SETUPMAN_ICON_H

#include "paths.h"

namespace XOS::SetupMan::Detail {

/**
 * @brief Verify a native icon or convert a PNG into the target's icon container.
 * @param input User-supplied PNG, ICO or ICNS.
 * @param stage Private directory for generated icons.
 * @param target Platform name.
 * @return Existing native file or temporary converted path.
 * @throws std::exception For bad image data, encoding errors or a failed write.
 */
[[nodiscard]] fs::path
PrepareIcon(const fs::path& input, const fs::path& stage, std::string_view target);

}

#endif
