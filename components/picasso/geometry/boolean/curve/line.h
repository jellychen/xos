/**
 * @file line.h
 * @brief Project positions onto finite directed segments.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_LINE_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_LINE_H

#include "../storage.h"
#include "point.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Directed segment parameterized from the first endpoint to the second.
 */
struct DLine {
    /**
     * @brief Controls in increasing parameter order.
     */
    DoublePoint pts_[2];

    /**
     * @brief Access an indexed component of the stored geometry.
     * @param n Zero-based component index.
     * @return The indexed component, borrowed for reference results.
     */
    const DoublePoint& operator[](int n) const {
        return pts_[n];
    }

    /**
     * @brief Access an indexed component of the stored geometry.
     * @param n Zero-based component index.
     * @return The indexed component, borrowed for reference results.
     */
    DoublePoint& operator[](int n) {
        return pts_[n];
    }

    /**
     * @brief Replace the stored geometry with the supplied components.
     * @param pts Control points in path order.
     * @return Borrowed dline within the current operation.
     */
    const DLine& Set(const FloatPoint pts[2]) {
        pts_[0] = pts[0];
        pts_[1] = pts[1];
        return *this;
    }

    /**
     * @brief Compute the parameter of an exactly collinear point.
     * @param xy Position to test in path coordinates.
     * @return Segment parameter or a negative value when the point misses.
     */
    double ExactPoint(const DoublePoint& xy) const;

    /**
     * @brief Test exact incidence on a horizontal segment.
     * @param xy Position to test in path coordinates.
     * @param left Lower horizontal limit in path units.
     * @param right Upper horizontal limit in path units.
     * @param y Vertical coordinate or scalar component.
     * @return Horizontal segment parameter or a negative value on a miss.
     */
    static double ExactPointH(const DoublePoint& xy, double left, double right, double y);

    /**
     * @brief Test exact incidence on a vertical segment.
     * @param xy Position to test in path coordinates.
     * @param top Lower vertical limit in path units.
     * @param bottom Upper vertical limit in path units.
     * @param x Horizontal coordinate or scalar component.
     * @return Vertical segment parameter or a negative value on a miss.
     */
    static double ExactPointV(const DoublePoint& xy, double top, double bottom, double x);

    /**
     * @brief Project the candidate onto the nearby curve.
     * @param xy Position to test in path coordinates.
     * @param unequal Whether the endpoint positions differ.
     * @return Candidate parameter or a negative value on a miss.
     */
    double NearPoint(const DoublePoint& xy, bool* unequal) const;

    /**
     * @brief Test whether the candidate is close to the directed ray.
     * @param xy Position to test in path coordinates.
     * @return True when the point projects sufficiently close to the ray.
     */
    bool NearRay(const DoublePoint& xy) const;

    /**
     * @brief Test proximity to a horizontal edge within its endpoint bounds.
     * @param xy Position to test in path coordinates.
     * @param left Lower horizontal limit in path units.
     * @param right Upper horizontal limit in path units.
     * @param y Vertical coordinate or scalar component.
     * @return Candidate parameter on the horizontal edge, or a negative value on a miss.
     */
    static double NearPointH(const DoublePoint& xy, double left, double right, double y);

    /**
     * @brief Test proximity to a vertical edge within its endpoint bounds.
     * @param xy Position to test in path coordinates.
     * @param top Lower vertical limit in path units.
     * @param bottom Upper vertical limit in path units.
     * @param x Horizontal coordinate or scalar component.
     * @return Candidate parameter on the vertical edge, or a negative value on a miss.
     */
    static double NearPointV(const DoublePoint& xy, double top, double bottom, double x);

    /**
     * @brief Evaluate the curve at a normalized parameter.
     * @param t Normalized curve parameter.
     * @return Position in path coordinates.
     */
    DoublePoint PtAtT(double t) const;
};

}

#endif
