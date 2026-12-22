/**
 * @file run-gap.h
 * @brief Describes a sample along adjacent control lines.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NET_RUN_GAP_H
#define TS_SOLID_NET_RUN_GAP_H

#include <cstddef>

namespace XOS::TS::Solid {

/**
 * @brief Gap along the less bent of the two control lines.
 */
struct RunGap {
    /**
     * @brief Index along the line.
     */
    std::size_t index_ = 0;

    /**
     * @brief Cumulative chord distance and transverse gap.
     */
    double position_ = 0., gap_ = 0.;
};

}

#endif
