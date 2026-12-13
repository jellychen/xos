/**
 * @file comparator.h
 * @brief Sweep geometry for comparator.
 */

/*
 * Copyright 2015 Google Inc.
 * Adapted from the Ganesh triangulators in Skia m144 under the BSD license in LICENSE.
 */

#ifndef XOS_PICASSO_XPU_CORE_COMPARATOR_H
#define XOS_PICASSO_XPU_CORE_COMPARATOR_H

#include "triangulator.h"

namespace XOS::Picasso::Xpu::Detail::Mesh {

/**
 * @brief Lexicographic vertex order along the selected sweep axis.
 */
struct Triangulator::Comparator {
    /**
     * @brief Primary ordering axis for the sweep.
     */
    enum class Direction {
        /**
         * @brief Advance along the y axis.
         */
        VERTICAL,

        /**
         * @brief Advance along the x axis.
         */
        HORIZONTAL
    };

    /**
     * @brief Initialize lexicographic vertex order along the selected sweep axis.
     * @param direction Primary sweep axis.
     */
    Comparator(Direction direction) : direction_(direction) {
    }

    /**
     * @brief Test strict lexicographic order along the sweep axis.
     * @param a First comparison operand.
     * @param b Second comparison operand.
     * @return True if the first point precedes the second in sweep order.
     */
    bool SweepLt(const FloatPoint& a, const FloatPoint& b) const;

    /**
     * @brief Primary sweep axis.
     */
    Direction direction_;
};

}

#endif
