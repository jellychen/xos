/**
 * @file float-conic.h
 * @brief Weighted controls and polynomial classification entry points.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_FLOAT_CONIC_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_FLOAT_CONIC_H

#include "float-point.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Classifies degeneracies and singularities of a cubic polynomial.
 */
enum class CubicType {
    /**
     * @brief Two parameters map to the same double point.
     */
    LOOP,

    /**
     * @brief The polynomial has distinct real inflection roots.
     */
    SERPENTINE,

    /**
     * @brief The two tangents meet at a finite cusp.
     */
    LOCAL_CUSP,

    /**
     * @brief The repeated singularity lies at infinity.
     */
    CUSP_AT_INFINITY,

    /**
     * @brief The highest-order coefficient vanishes.
     */
    QUADRATIC,

    /**
     * @brief All controls lie on the same line or coincide.
     */
    LINE_OR_POINT
};

/**
 * @brief Use the inflection discriminant to classify singularities and degree.
 * @param inputPoints Four cubic controls in increasing parameter order.
 * @param t Normalized curve parameter.
 * @param s Third scalar operand.
 * @param d Fourth scalar operand.
 * @return Classification of the supplied cubic.
 */
CubicType ClassifyCubic(const FloatPoint* inputPoints, double* t, double* s, double* d = nullptr);

/**
 * @brief Locate the parameter minimizing the squared derivative.
 * @param src Source controls in path order.
 * @return Interior split parameter or zero when no split is needed.
 */
float FindQuadMaxCurvature(const FloatPoint* src);

/**
 * @brief Split at an interior curvature maximum when one exists.
 * @param src Source controls in path order.
 * @param dst Caller storage for the resulting controls.
 * @return Number of resulting quadratic pieces.
 */
int ChopQuadAtMaxCurvature(const FloatPoint* src, FloatPoint* dst);

/**
 * @brief Rational quadratic with an explicit middle weight and unit endpoint weights.
 */
struct FloatConic {
    /**
     * @brief Controls in increasing parameter order.
     */
    FloatPoint pts_[3];

    /**
     * @brief Rational weight of the middle control.
     */
    float w_;

    /**
     * @brief Initialize the float conic.
     */
    FloatConic() = default;

    /**
     * @brief Initialize the float conic.
     * @param pts Control points in path order.
     * @param w Rational weight of the middle control.
     */
    FloatConic(const FloatPoint* pts, float w) : pts_{pts[0], pts[1], pts[2]}, w_(w) {
    }
};

}

#endif
