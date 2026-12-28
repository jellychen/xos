/** @file drop-curve.h
 *  @brief One second of measured object Z in scene millimeters. Never serialized.
 */
#ifndef APP_SR3D_MODEL_DROP_CURVE_H
#define APP_SR3D_MODEL_DROP_CURVE_H
#include "motion.h"
#include <optional>

namespace XOS::Sr3d::Detail {
struct DropCurve {
    static constexpr int          kTicks = 120;
    std::array<float, kTicks + 1> z_{};
    int                           last_ = -1;
    std::optional<MotionPose>     launch_;
};

struct DropTrace {
    DropCurve current_, previous_;
};
}
#endif
