/**
 * @file v.h
 * @brief Place a localized single-line caption.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_LABEL_V_H
#define APP_SR3D_COMPONENTS_MODULE_LABEL_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Place a localized single-line caption.
 * @param key Catalog key or literal text.
 * @param size Size in logical points.
 * @param ink Foreground color.
 * @param align Horizontal text alignment.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node Label(Key key, float size = kBodySize, Key ink = kText, Key align = "left");

}

#endif
