/**
 * @file net-shape.h
 * @brief Records the dimensions of a tensor control net.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NET_NET_SHAPE_H
#define TS_SOLID_NET_NET_SHAPE_H

#include "control-net.h"

namespace XOS::TS::Solid {

/**
 * @brief Degree and control counts in natural axis order.
 */
struct NetShape {
    /**
     * @brief U and V polynomial degrees.
     */
    std::array<unsigned, 2> degree_{};

    /**
     * @brief Control counts including both boundaries.
     */
    NetIndex count_{};
};

}

#endif
