/**
 * @file v.h
 * @brief Review print risks separately from mesh validation.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_PRINT_PROPERTIES_V_H
#define APP_SR3D_COMPONENTS_MODULE_PRINT_PROPERTIES_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Review print risks separately from mesh validation.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node PrintProperties(const Dispatch& send);

}

#endif
