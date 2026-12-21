/**
 * @file wall-run.h
 * @brief Describes a classified interval on a mating plane.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_WALL_RUN_H
#define TS_SOLID_QUERY_WALL_RUN_H

namespace XOS::TS::Solid {

/**
 * @brief Wall passage, concave or convex radius, obstruction, exterior, hole or raised material.
 */
enum class WallVerdict {
    FLAT,
    ROOT_RADIUS,
    CORNER_RADIUS,
    BEHIND,
    OFF,
    OPEN,
    PROUD
};

/**
 * @brief A constant classification up to the next run or the end of the line.
 */
struct WallRun {
    /**
     * @brief Start fraction measured from the supplied first endpoint.
     */
    double from_;

    /**
     * @brief Classification on this interval.
     */
    WallVerdict verdict_;
};

}

#endif
