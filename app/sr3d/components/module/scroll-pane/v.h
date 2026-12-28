/**
 * @file v.h
 * @brief Provide a six-point overlay thumb with a full twelve-point drag target.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_SCROLL_PANE_V_H
#define APP_SR3D_COMPONENTS_MODULE_SCROLL_PANE_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Provide a six-point overlay thumb with a full twelve-point drag target.
 * @param id Stable ID for preserving the scroll position.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node ScrollPane(Key id);

}

#endif
