/**
 * @file reduce-order.h
 * @brief Reduce degenerate controls without changing the represented boundary.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_REDUCE_ORDER_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_REDUCE_ORDER_H

#include "../storage.h"
#include "cubic.h"
#include "line.h"
#include "quad.h"

namespace XOS::Picasso::Detail::Boolean {

struct FloatConic;
struct FloatPoint;

union ReduceOrder {
    /**
     * @brief Determines whether degree reduction may emit quadratic controls.
     */
    enum Quadratics {
        /**
         * @brief No quadratics for quadratics.
         */
        NO_QUADRATICS,

        /**
         * @brief Allow quadratics for quadratics.
         */
        ALLOW_QUADRATICS
    };

    /**
     * @brief Choose the lowest polynomial degree preserving the curve.
     * @param cubic Cubic controls in path order.
     * @param allowQuadratics Whether reduction may emit a quadratic.
     * @return Degree of the reduced polynomial.
     */
    int Reduce(const DCubic& cubic, Quadratics allowQuadratics);

    /**
     * @brief Choose the lowest polynomial degree preserving the curve.
     * @param line Directed line used for projection or intersection.
     * @return Degree of the reduced polynomial.
     */
    int Reduce(const DLine& line);

    /**
     * @brief Choose the lowest polynomial degree preserving the curve.
     * @param quad Quadratic controls in path order.
     * @return Degree of the reduced polynomial.
     */
    int Reduce(const DQuad& quad);

    /**
     * @brief Access the weighted quadratic representation.
     * @param c First scalar operand.
     * @param reducePts Destination for the reduced control sequence.
     * @return Weighted quadratic controls.
     */
    static ContourPath::Verb Conic(const FloatConic& c, FloatPoint* reducePts);

    /**
     * @brief Access the four-control polynomial representation.
     * @param a Source control sequence.
     * @param reducePts Destination for the reduced control sequence.
     * @return Four cubic controls in increasing parameter order.
     */
    static ContourPath::Verb Cubic(const FloatPoint a[4], FloatPoint* reducePts);

    /**
     * @brief Access the polynomial quadratic representation.
     * @param a Source control sequence.
     * @param reducePts Destination for the reduced control sequence.
     * @return Three controls of the polynomial quadratic.
     */
    static ContourPath::Verb Quad(const FloatPoint a[3], FloatPoint* reducePts);

    /**
     * @brief Directed line endpoints.
     */
    DLine line_;

    /**
     * @brief Polynomial quadratic controls.
     */
    DQuad quad_;

    /**
     * @brief Polynomial cubic controls.
     */
    DCubic cubic_;
};

}

#endif
