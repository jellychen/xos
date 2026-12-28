/**
 * @file v.h
 * @brief Align secondary and primary actions along the bottom edge.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_WINDOW_FOOTER_V_H
#define APP_SR3D_COMPONENTS_MODULE_WINDOW_FOOTER_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Align secondary and primary actions along the bottom edge.
 * @param content Child declaration transferred into this container.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node WindowFooter(Node&& content);

}

#endif
