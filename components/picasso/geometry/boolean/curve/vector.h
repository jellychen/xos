/**
 * @file vector.h
 * @brief Double-precision vectors and orientation tests.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_VECTOR_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_VECTOR_H

#include "arithmetic.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Double-precision displacement for tangent and orientation tests.
 */
struct DoubleVector {
    /**
     * @brief Horizontal coordinate in path units.
     */
    double x_;

    /**
     * @brief Vertical coordinate in path units.
     */
    double y_;

    /**
     * @brief Replace the stored geometry with the supplied components.
     * @param pt Candidate position in path coordinates.
     * @return Borrowed direction in path units.
     */
    DoubleVector& Set(const FloatVector& pt) {
        x_ = pt.x_;
        y_ = pt.y_;
        return *this;
    }

    /**
     * @brief Accumulate the displacement in place.
     * @param v Other value in this component-wise operation.
     */
    void operator+=(const DoubleVector& v) {
        x_ += v.x_;
        y_ += v.y_;
    }

    /**
     * @brief Subtract the displacement in place.
     * @param v Other value in this component-wise operation.
     */
    void operator-=(const DoubleVector& v) {
        x_ -= v.x_;
        y_ -= v.y_;
    }

    /**
     * @brief Divide the components in place.
     * @param s Other value in this component-wise operation.
     */
    void operator/=(const double s) {
        x_ /= s;
        y_ /= s;
    }

    /**
     * @brief Scale the components in place.
     * @param s Other value in this component-wise operation.
     */
    void operator*=(const double s) {
        x_ *= s;
        y_ *= s;
    }

    /**
     * @brief Round both displacement components to storage precision.
     * @return Direction in path units.
     */
    FloatVector AsFloatVector() const {
        FloatVector v = {DoubleToScalar(x_), DoubleToScalar(y_)};
        return v;
    }

    /**
     * @brief Determine relative orientation by the signed cross product.
     * @param a Displacement in path coordinates.
     * @return Signed product in squared path units.
     */
    double Cross(const DoubleVector& a) const {
        return x_ * a.y_ - y_ * a.x_;
    }

    /*
     * Treat nearly coincident directions as parallel.
     * uses ulps epsilon == 16
     */

    /**
     * @brief Suppress numerical noise between nearly parallel directions.
     * @param a Displacement in path coordinates.
     * @return Signed product in squared path units.
     */
    double CrossCheck(const DoubleVector& a) const {
        double xy = x_ * a.y_;
        double yx = y_ * a.x_;
        return AlmostEqualUlps(xy, yx) ? 0 : xy - yx;
    }

    /*
     * allow tinier numbers
     */

    /**
     * @brief Compare oriented products without the near-zero shortcut.
     * @param a Displacement in path coordinates.
     * @return Signed product in squared path units.
     */
    double CrossNoNormalCheck(const DoubleVector& a) const {
        double xy = x_ * a.y_;
        double yx = y_ * a.x_;
        return AlmostEqualUlpsNoNormalCheck(xy, yx) ? 0 : xy - yx;
    }

    /**
     * @brief Evaluate the scalar product of two displacements.
     * @param a Displacement in path coordinates.
     * @return Signed product in squared path units.
     */
    double Dot(const DoubleVector& a) const {
        return x_ * a.x_ + y_ * a.y_;
    }

    /**
     * @brief Read the Euclidean norm in path units.
     * @return Euclidean norm in path units.
     */
    double Length() const {
        return sqrt(LengthSquared());
    }

    /**
     * @brief Measure the squared Euclidean norm.
     * @return Squared magnitude in path units.
     */
    double LengthSquared() const {
        return x_ * x_ + y_ * y_;
    }

    /**
     * @brief Scale the coefficients to a unit normal where possible.
     * @return Borrowed direction in path units.
     */
    DoubleVector& Normalize() {
        double inverseLength = IeeeDivide(1, this->Length());
        x_ *= inverseLength;
        y_ *= inverseLength;
        return *this;
    }

    /**
     * @brief Reject infinite coordinates and unordered floating-point values.
     * @return True when all tested values are finite.
     */
    bool IsFinite() const {
        return Boolean::IsFinite(x_, y_);
    }
};

}

#endif
