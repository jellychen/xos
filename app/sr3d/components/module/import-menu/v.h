/**
 * @file v.h
 * @brief Declare the object workspace import choices.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_IMPORT_MENU_V_H
#define APP_SR3D_COMPONENTS_MODULE_IMPORT_MENU_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Route each source type to its own native file filter.
 * @param send Window-local action publisher.
 * @return Intrinsically sized menu content.
 */
[[nodiscard]] Node ImportMenu(const Dispatch& send);

}
#endif
