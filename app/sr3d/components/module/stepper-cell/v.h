/**
 * @file v.h
 * @brief Adjust a bounded numeric property with two discrete commands.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_STEPPER_CELL_V_H
#define APP_SR3D_COMPONENTS_MODULE_STEPPER_CELL_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Adjust a bounded numeric property with two discrete commands.
 * @param key Catalog key or literal text.
 * @param value Current display value.
 * @param minus Decrement callback.
 * @param plus Increment callback.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node StepperCell(Key key, Key value, const Click& minus, const Click& plus);

}

#endif
