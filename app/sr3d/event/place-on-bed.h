/**
 * @file place-on-bed.h
 * @brief Request placement of the selection on the world XY plane.
 */
#ifndef APP_SR3D_EVENT_PLACE_ON_BED_H
#define APP_SR3D_EVENT_PLACE_ON_BED_H

namespace XOS::Sr3d::Detail {

/** @brief The dashboard resolves the current group from this window only. */
struct PlaceOnBed {
    /** @brief Preserve group offsets by default. Center uses the world XY origin. */
    enum class Policy {
        GROUP,
        INDIVIDUAL,
        CENTER
    };
    Policy policy_ = Policy::GROUP;
};

}
#endif
