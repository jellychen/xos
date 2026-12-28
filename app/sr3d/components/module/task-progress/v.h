/**
 * @file v.h
 * @brief Shared indeterminate geometry task indicator.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_TASK_PROGRESS_V_H
#define APP_SR3D_COMPONENTS_MODULE_TASK_PROGRESS_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Animate an indeterminate track without manufacturing a completion percentage.
 * @param animate Enable motion when the user permits animation.
 * @return A low-contrast progress rail with a window-local moving segment.
 */
[[nodiscard]] Node TaskProgress(bool animate);

}

#endif
