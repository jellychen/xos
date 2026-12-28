/**
 * @file axis.cc
 * @brief Local endpoint editing for a directed segment.
 */

#include "axis.h"

namespace XOS::Nerion {

/**
 * @brief Construct a segment independently of camera and device state.
 * @param start First point in node space.
 * @param target Second point in node space.
 */
Axis::Axis(Vec3 start, Vec3 target) : EditorControl(10), start_(start), target_(target) {
}

/**
 * @brief Replace both stored endpoints after cancelling the current preview.
 * @param start New local start.
 * @param target New local end.
 * @return This axis.
 */
Axis& Axis::SetData(Vec3 start, Vec3 target) {
    Cancel();
    start_  = start;
    target_ = target;
    return *this;
}

/**
 * @brief Change only the first endpoint.
 * @param start New local start.
 * @return This axis.
 */
Axis& Axis::SetStart(Vec3 start) {
    Cancel();
    start_ = start;
    return *this;
}

/**
 * @brief Change only the second endpoint.
 * @param target New local end.
 * @return This axis.
 */
Axis& Axis::SetTarget(Vec3 target) {
    Cancel();
    target_ = target;
    return *this;
}

}
