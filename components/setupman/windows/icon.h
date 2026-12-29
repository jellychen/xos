/**
 * @file icon.h
 * @brief Declares Windows installer icon embedding.
 */

#ifndef XOS_SETUPMAN_WINDOWS_ICON_H
#define XOS_SETUPMAN_WINDOWS_ICON_H

#include "../paths.h"

namespace XOS::SetupMan::Detail {

/**
 * @brief Install the images and group from an ICO file in a staged executable.
 * @param executable Fresh copy of the Windows template.
 * @param icon ICO file containing one or more resolutions.
 * @throws std::exception For invalid images or Windows resource errors.
 */
void SetIcon(const fs::path& executable, const fs::path& icon);

}

#endif
