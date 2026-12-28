/**
 * @file v.h
 * @brief Share material labels between the inspector and tree.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_MATERIAL_LABEL_V_H
#define APP_SR3D_COMPONENTS_MODULE_MATERIAL_LABEL_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Read a target-specific preset key.
 * @param index Zero-based option index.
 * @param value Current display value.
 * @return A localized material key.
 */
[[nodiscard]] Key PresetTitle(int index, int value);

}

#endif
