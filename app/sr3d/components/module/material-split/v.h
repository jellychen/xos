/**
 * @file v.h
 * @brief Declaration of the material comparison divider.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_MATERIAL_SPLIT_V_H
#define APP_SR3D_COMPONENTS_MODULE_MATERIAL_SPLIT_V_H
#include "../base/base.h"

namespace XOS::Sr3d::Detail {
/**
 * @brief Drag the comparison divider in thousandths of the canvas width.
 * @param canvas Current viewport frame.
 * @param position Committed split position.
 * @param send Window command publisher.
 * @param action Distinguish surface material comparison from geometry comparison.
 * @return Capturable native divider.
 */
[[nodiscard]] Node MaterialSplit(
    const SkRect& canvas, int position, const Dispatch& send, Command action = Command::FINISH_SPLIT);
}
#endif
