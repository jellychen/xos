/**
 * @file v.h
 * @brief Pair a label with a value control of independent width.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_PROPERTY_CELL_V_H
#define APP_SR3D_COMPONENTS_MODULE_PROPERTY_CELL_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Pair a label with a value control of independent width.
 * @param key Catalog key or literal text.
 * @param content Child declaration transferred into this container.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node PropertyCell(Key key, Node&& content);

}

#endif
