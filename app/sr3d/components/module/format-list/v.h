/**
 * @file v.h
 * @brief Select the format independently of the file name.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_FORMAT_LIST_V_H
#define APP_SR3D_COMPONENTS_MODULE_FORMAT_LIST_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Select the format independently of the file name.
 * @param selected Currently selected index.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node FormatList(int selected, const Dispatch& send);

}

#endif
