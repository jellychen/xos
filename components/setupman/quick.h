/**
 * @file quick.h
 * @brief Declares the compact project format used by SetupMan's visual editor.
 */

#ifndef XOS_SETUPMAN_QUICK_H
#define XOS_SETUPMAN_QUICK_H

#include "package.h"

namespace XOS::SetupMan::Detail {

/**
 * @brief Expand simple executable paths into the normal platform sections.
 * @param project Owned INI settings, replaced only when compact keys are present.
 * @param base Directory used for relative program paths.
 * @throws std::exception On missing executables or invalid project fields.
 */
void ExpandProject(Ini& project, const fs::path& base);

}

#endif
