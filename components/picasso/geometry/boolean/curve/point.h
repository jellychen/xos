/**
 * @file point.h
 * @brief Double-precision positions, displacements and coincidence predicates.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_POINT_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_POINT_H

#include "../storage.h"
#include "arithmetic.h"
#include "vector.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Test agreement within the selected ULP budget.
 * @param pt1 First control of the candidate edge.
 * @param pt2 Second control of the candidate edge.
 * @return Whether agreement within the selected ULP budget holds.
 */
inline bool AlmostEqualUlps(const FloatPoint& pt1, const FloatPoint& pt2) {
    return AlmostEqualUlps(pt1.x_, pt2.x_) && AlmostEqualUlps(pt1.y_, pt2.y_);
}

/**
 * @brief Double-precision position used when refining a contact.
 */
struct DoublePoint {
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
     */
    void Set(const FloatPoint& pt) {
        x_ = pt.x_;
        y_ = pt.y_;
    }

    /**
     * @brief Compute the directed component difference.
     * @param a Other value in this component-wise operation.
     * @param b Other value in this component-wise operation.
     * @return Result of the component-wise operation.
     */
    friend DoubleVector operator-(const DoublePoint& a, const DoublePoint& b) {
        return {a.x_ - b.x_, a.y_ - b.y_};
    }

    /**
     * @brief Compare corresponding components for exact equality.
     * @param a Other value in this component-wise operation.
     * @param b Other value in this component-wise operation.
     * @return True when all components agree.
     */
    friend bool operator==(const DoublePoint& a, const DoublePoint& b) {
        return a.x_ == b.x_ && a.y_ == b.y_;
    }

    /**
     * @brief Detect unequal components.
     * @param a Other value in this component-wise operation.
     * @param b Other value in this component-wise operation.
     * @return True when any component differs.
     */
    friend bool operator!=(const DoublePoint& a, const DoublePoint& b) {
        return a.x_ != b.x_ || a.y_ != b.y_;
    }

    /**
     * @brief Replace the stored value with a copy.
     * @param pt Other value in this component-wise operation.
     */
    void operator=(const FloatPoint& pt) {
        x_ = pt.x_;
        y_ = pt.y_;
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
     * @brief Add corresponding components.
     * @param v Other value in this component-wise operation.
     * @return Result of the component-wise operation.
     */
    DoublePoint operator+(const DoubleVector& v) {
        DoublePoint result = *this;
        result += v;
        return result;
    }

    /**
     * @brief Compute the directed component difference.
     * @param v Other value in this component-wise operation.
     * @return Result of the component-wise operation.
     */
    DoublePoint operator-(const DoubleVector& v) {
        DoublePoint result = *this;
        result -= v;
        return result;
    }

    /*
     * note: this can not be implemented with
     * because that will not take the magnitude of the values into account
     */

    /**
     * @brief Test whether the value is dequal at single-precision tolerance.
     * @param a Position in path coordinates.
     * @return True when the value is dequal at single-precision tolerance.
     */
    bool ApproximatelyDEqual(const DoublePoint& a) const {
        if (Boolean::ApproximatelyEqual(x_, a.x_) && Boolean::ApproximatelyEqual(y_, a.y_)) {
            return true;
        }
        if (!RoughlyEqualUlps(x_, a.x_) || !RoughlyEqualUlps(y_, a.y_)) {
            return false;
        }

        /*
         * OPTIMIZATION: can we compare against distSq instead ?
         */
        double dist    = Distance(a);
        double tiniest = std::min(std::min(std::min(x_, a.x_), y_), a.y_);
        double largest = std::max(std::max(std::max(x_, a.x_), y_), a.y_);
        largest        = std::max(largest, -tiniest);

        /*
         * is the dist within ULPS tolerance?
         */
        return AlmostDequalUlps(largest, largest + dist);
    }

    /**
     * @brief Test whether the value is dequal at single-precision tolerance.
     * @param a Position in path coordinates.
     * @return True when the value is dequal at single-precision tolerance.
     */
    bool ApproximatelyDEqual(const FloatPoint& a) const {
        DoublePoint dA;
        dA.Set(a);
        return ApproximatelyDEqual(dA);
    }

    /**
     * @brief Test whether the operands are equal at single-precision tolerance.
     * @param a Position in path coordinates.
     * @return True when the operands are equal at single-precision tolerance.
     */
    bool ApproximatelyEqual(const DoublePoint& a) const {
        if (Boolean::ApproximatelyEqual(x_, a.x_) && Boolean::ApproximatelyEqual(y_, a.y_)) {
            return true;
        }
        if (!RoughlyEqualUlps(x_, a.x_) || !RoughlyEqualUlps(y_, a.y_)) {
            return false;
        }

        /*
         * OPTIMIZATION: can we compare against distSq instead ?
         */
        double dist    = Distance(a);
        double tiniest = std::min(std::min(std::min(x_, a.x_), y_), a.y_);
        double largest = std::max(std::max(std::max(x_, a.x_), y_), a.y_);
        largest        = std::max(largest, -tiniest);

        /*
         * is the dist within ULPS tolerance?
         */
        return AlmostPequalUlps(largest, largest + dist);
    }

    /**
     * @brief Test whether the operands are equal at single-precision tolerance.
     * @param a Position in path coordinates.
     * @return True when the operands are equal at single-precision tolerance.
     */
    bool ApproximatelyEqual(const FloatPoint& a) const {
        DoublePoint dA;
        dA.Set(a);
        return ApproximatelyEqual(dA);
    }

    /**
     * @brief Test whether the operands are equal at single-precision tolerance.
     * @param a Position in path coordinates.
     * @param b Position in path coordinates.
     * @return True when the operands are equal at single-precision tolerance.
     */
    static bool ApproximatelyEqual(const FloatPoint& a, const FloatPoint& b) {
        if (Boolean::ApproximatelyEqual(a.x_, b.x_) && Boolean::ApproximatelyEqual(a.y_, b.y_)) {
            return true;
        }
        if (!RoughlyEqualUlps(a.x_, b.x_) || !RoughlyEqualUlps(a.y_, b.y_)) {
            return false;
        }
        DoublePoint dA, dB;
        dA.Set(a);
        dB.Set(b);

        /*
         * OPTIMIZATION: can we compare against distSq instead ?
         */
        double dist    = dA.Distance(dB);
        float  tiniest = std::min(std::min(std::min(a.x_, b.x_), a.y_), b.y_);
        float  largest = std::max(std::max(std::max(a.x_, b.x_), a.y_), b.y_);
        largest        = std::max(largest, -tiniest);

        /*
         * is dist within ULPS tolerance?
         */
        return AlmostDequalUlps((double)largest, largest + dist);
    }

    /**
     * @brief Test whether the value is zero at single-precision tolerance.
     * @return True when the value is zero at single-precision tolerance.
     */
    bool ApproximatelyZero() const {
        return Boolean::ApproximatelyZero(x_) && Boolean::ApproximatelyZero(y_);
    }

    /**
     * @brief Round both position components to storage precision.
     * @return Position in path coordinates.
     */
    FloatPoint AsFloatPoint() const {
        FloatPoint pt = {DoubleToScalar(x_), DoubleToScalar(y_)};
        return pt;
    }

    /**
     * @brief Read the Euclidean separation in path units.
     * @param a Position in path coordinates.
     * @return Euclidean separation in path units.
     */
    double Distance(const DoublePoint& a) const {
        DoubleVector temp = *this - a;
        return temp.Length();
    }

    /**
     * @brief Measure squared separation without a square root.
     * @param a Position in path coordinates.
     * @return Squared separation in path units.
     */
    double DistanceSquared(const DoublePoint& a) const {
        DoubleVector temp = *this - a;
        return temp.LengthSquared();
    }

    /**
     * @brief Evaluate the midpoint of the current interval.
     * @param a Position in path coordinates.
     * @param b Position in path coordinates.
     * @return Position in path coordinates.
     */
    static DoublePoint Mid(const DoublePoint& a, const DoublePoint& b) {
        DoublePoint result;
        result.x_ = (a.x_ + b.x_) / 2;
        result.y_ = (a.y_ + b.y_) / 2;
        return result;
    }

    /**
     * @brief Test whether the operands are equal at coarse tolerance.
     * @param a Position in path coordinates.
     * @return True when the operands are equal at coarse tolerance.
     */
    bool RoughlyEqual(const DoublePoint& a) const {
        if (Boolean::RoughlyEqual(x_, a.x_) && Boolean::RoughlyEqual(y_, a.y_)) {
            return true;
        }

        /*
         * OPTIMIZATION: can we compare against distSq instead ?
         */
        double dist    = Distance(a);
        double tiniest = std::min(std::min(std::min(x_, a.x_), y_), a.y_);
        double largest = std::max(std::max(std::max(x_, a.x_), y_), a.y_);
        largest        = std::max(largest, -tiniest);

        /*
         * is the dist within ULPS tolerance?
         */
        return RoughlyEqualUlps(largest, largest + dist);
    }

    /**
     * @brief Test whether the operands are equal at coarse tolerance.
     * @param a Position in path coordinates.
     * @param b Position in path coordinates.
     * @return True when the operands are equal at coarse tolerance.
     */
    static bool RoughlyEqual(const FloatPoint& a, const FloatPoint& b) {
        if (!RoughlyEqualUlps(a.x_, b.x_) && !RoughlyEqualUlps(a.y_, b.y_)) {
            return false;
        }
        DoublePoint dA, dB;
        dA.Set(a);
        dB.Set(b);

        /*
         * OPTIMIZATION: can we compare against distSq instead ?
         */
        double dist    = dA.Distance(dB);
        float  tiniest = std::min(std::min(std::min(a.x_, b.x_), a.y_), b.y_);
        float  largest = std::max(std::max(std::max(a.x_, b.x_), a.y_), b.y_);
        largest        = std::max(largest, -tiniest);

        /*
         * is dist within ULPS tolerance?
         */
        return RoughlyEqualUlps((double)largest, largest + dist);
    }

    /*
     * very light weight check, should only be used for inequality check
     */

    /**
     * @brief Test whether the operands are equal at widest tolerance.
     * @param a Position in path coordinates.
     * @param b Position in path coordinates.
     * @return True when the operands are equal at widest tolerance.
     */
    static bool WayRoughlyEqual(const FloatPoint& a, const FloatPoint& b) {
        float largestNumber =
            std::max(TAbs(a.x_), std::max(TAbs(a.y_), std::max(TAbs(b.x_), TAbs(b.y_))));
        FloatVector diffs       = a - b;
        float       largestDiff = std::max(TAbs(diffs.x_), TAbs(diffs.y_));
        return RoughlyZeroWhenComparedTo(largestDiff, largestNumber);
    }

    /*
     * utilities callable by the user from the debugger when the implementation code is linked in
     */
};

}

#endif
