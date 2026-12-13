/**
 * @file classification.cc
 * @brief Classify singularities and locate derivative roots before subdivision.
 */

/*
 * Copyright 2006 The Android Open Source Project
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "../storage.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Apply de Casteljau interpolation to both halves of a quadratic.
 * @param p Source control sequence.
 * @param q Source control sequence.
 * @param t Normalized curve parameter.
 */
static void ChopQuadAt(const FloatPoint* p, FloatPoint* q, float t) {
    q[0] = p[0];
    q[1] = p[0] + (p[1] - p[0]) * t;
    q[3] = p[1] + (p[2] - p[1]) * t;
    q[2] = q[1] + (q[3] - q[1]) * t;
    q[4] = p[2];
}

/**
 * @brief Locate the parameter minimizing the squared derivative.
 * @param src Source controls in path order.
 * @return Interior split parameter or zero when no split is needed.
 */
Scalar FindQuadMaxCurvature(const FloatPoint src[3]) {
    Scalar coefficientAx = src[1].x_ - src[0].x_;
    Scalar coefficientAy = src[1].y_ - src[0].y_;
    Scalar coefficientBx = src[0].x_ - src[1].x_ - src[1].x_ + src[2].x_;
    Scalar coefficientBy = src[0].y_ - src[1].y_ - src[1].y_ + src[2].y_;

    Scalar numer = -(coefficientAx * coefficientBx + coefficientAy * coefficientBy);
    Scalar denom = coefficientBx * coefficientBx + coefficientBy * coefficientBy;
    if (denom < 0) {
        numer = -numer;
        denom = -denom;
    }
    if (numer <= 0) {
        return 0;
    }

    /*
     * Also catches denom=0.
     */
    if (numer >= denom) {
        return 1;
    }
    Scalar t = numer / denom;

    return t;
}

/**
 * @brief Split at an interior curvature maximum when one exists.
 * @param src Source controls in path order.
 * @param dst Caller storage for the resulting controls.
 * @return Number of resulting quadratic pieces.
 */
int ChopQuadAtMaxCurvature(const FloatPoint src[3], FloatPoint dst[5]) {
    Scalar t = FindQuadMaxCurvature(src);
    if (t > 0 && t < 1) {
        ChopQuadAt(src, dst, t);
        return 2;
    } else {
        memcpy(dst, src, 3 * sizeof(FloatPoint));
        return 1;
    }
}

/**
 * @brief Evaluate the oriented control triangle used in cubic classification.
 * @param p0 Initial control in path coordinates.
 * @param p1 Second control in path coordinates.
 * @param p2 Third control in path coordinates.
 * @return Signed area contribution to the cubic discriminant.
 */
static double CalcDotCrossCubic(const FloatPoint& p0, const FloatPoint& p1, const FloatPoint& p2) {
    const double xComp = (double)p0.x_ * ((double)p1.y_ - (double)p2.y_);
    const double yComp = (double)p0.y_ * ((double)p2.x_ - (double)p1.x_);
    const double wComp = (double)p1.x_ * (double)p2.y_ - (double)p1.y_ * (double)p2.x_;
    return (xComp + yComp + wComp);
}

/*
 * Returns a positive power of 2 that, when multiplied by n, and excepting the two edge cases listed
 * below, shifts the exponent of n to yield a magnitude somewhere inside [1..2).
 * Returns 2^1023 if abs(n) < 2^-1022 (including 0).
 * Returns NaN if n is Inf or NaN.
 */

/**
 * @brief Choose a power-of-two rescaling that preserves significand bits.
 * @param n Element count or control index.
 * @return Binary scale chosen to avoid intermediate overflow.
 */
inline static double PreviousInversePow2(double n) {
    uint64_t bits;
    memcpy(&bits, &n, sizeof(double));

    /*
     * exp=-exp
     */
    bits = ((1023llu * 2 << 52) + ((1llu << 52) - 1)) - bits;

    /*
     * mantissa=1.0, sign=0
     */
    bits &= (0x7ffllu) << 52;
    memcpy(&n, &bits, sizeof(double));
    return n;
}

/**
 * @brief Store the ordered homogeneous roots of the inflection equation.
 * @param t0 Initial sample on the curve.
 * @param s0 Initial sample of the parameter interval.
 * @param t1 First curve parameter.
 * @param s1 Initial location of the first range.
 * @param t Normalized curve parameter.
 * @param s Fourth scalar operand.
 */
inline static void
WriteCubicInflectionRoots(double t0, double s0, double t1, double s1, double* t, double* s) {
    t[0] = t0;
    s[0] = s0;

    /*
     * This copysign/abs business orients the implicit function so positive values are always on the
     * "left" side of the curve.
     */
    t[1] = -copysign(t1, t1 * s1);
    s[1] = -fabs(s1);

    /*
     * Ensure t[0]/s[0] <= t[1]/s[1] (s[1] is negative from above).
     */
    if (copysign(s[1], s[0]) * t[0] > -fabs(s[0]) * t[1]) {
        using std::swap;
        swap(t[0], t[1]);
        swap(s[0], s[1]);
    }
}

/**
 * @brief Use the inflection discriminant to classify singularities and degree.
 * @param inputPoints Four cubic controls in increasing parameter order.
 * @param t Normalized curve parameter.
 * @param s Third scalar operand.
 * @param d Fourth scalar operand.
 * @return Classification of the supplied cubic.
 */
CubicType ClassifyCubic(const FloatPoint inputPoints[4], double t[2], double s[2], double d[4]) {
    /*
     * Find the cubic's inflection function, I = [T^3  -3T^2  3T  -1] dot D. (D0 will always be 0
     * for integral cubics.)
     * See "Resolution Independent Curve Rendering using Programmable Graphics Hardware",
     * 4.2 Curve Categorization:
     * https://www.microsoft.com/en-us/research/wp-content/uploads/2005/01/p1000-loop.pdf
     */
    double coefficientA1 = CalcDotCrossCubic(inputPoints[0], inputPoints[3], inputPoints[2]);
    double coefficientA2 = CalcDotCrossCubic(inputPoints[1], inputPoints[0], inputPoints[3]);
    double coefficientA3 = CalcDotCrossCubic(inputPoints[2], inputPoints[1], inputPoints[0]);

    double coefficientD3 = 3 * coefficientA3;
    double coefficientD2 = coefficientD3 - coefficientA2;
    double coefficientD1 = coefficientD2 - coefficientA2 + coefficientA1;

    /*
     * Shift the exponents in D so the largest magnitude falls somewhere in 1..2. This protects us
     * from overflow down the road while solving for roots and KLM functionals.
     */
    double maxDeterminant =
        std::max(std::max(fabs(coefficientD1), fabs(coefficientD2)), fabs(coefficientD3));
    double norm = PreviousInversePow2(maxDeterminant);
    coefficientD1 *= norm;
    coefficientD2 *= norm;
    coefficientD3 *= norm;

    if (d) {
        d[3] = coefficientD3;
        d[2] = coefficientD2;
        d[1] = coefficientD1;
        d[0] = 0;
    }

    /*
     * Now use the inflection function to classify the cubic.
     * See "Resolution Independent Curve Rendering using Programmable Graphics Hardware",
     * 4.4 Integral Cubics:
     * https://www.microsoft.com/en-us/research/wp-content/uploads/2005/01/p1000-loop.pdf
     */
    if (0 != coefficientD1) {
        double discr = 3 * coefficientD2 * coefficientD2 - 4 * coefficientD1 * coefficientD3;

        /*
         * Serpentine.
         */
        if (discr > 0) {
            if (t && s) {
                double q = 3 * coefficientD2 + copysign(sqrt(3 * discr), coefficientD2);
                WriteCubicInflectionRoots(q, 6 * coefficientD1, 2 * coefficientD3, q, t, s);
            }
            return CubicType::SERPENTINE;

            /*
             * Loop.
             */
        } else if (discr < 0) {
            if (t && s) {
                double q = coefficientD2 + copysign(sqrt(-discr), coefficientD2);
                WriteCubicInflectionRoots(
                    q,
                    2 * coefficientD1,
                    2 * (coefficientD2 * coefficientD2 - coefficientD3 * coefficientD1),
                    coefficientD1 * q,
                    t,
                    s);
            }
            return CubicType::LOOP;

            /*
             * Cusp.
             */
        } else {
            if (t && s) {
                WriteCubicInflectionRoots(
                    coefficientD2, 2 * coefficientD1, coefficientD2, 2 * coefficientD1, t, s);
            }
            return CubicType::LOCAL_CUSP;
        }
    } else {
        /*
         * Cusp at T=infinity.
         */
        if (0 != coefficientD2) {
            if (t && s) {
                /*
                 * T1=infinity.
                 */
                WriteCubicInflectionRoots(coefficientD3, 3 * coefficientD2, 1, 0, t, s);
            }
            return CubicType::CUSP_AT_INFINITY;

            /*
             * Degenerate.
             */
        } else {
            if (t && s) {
                /*
                 * T0=T1=infinity.
                 */
                WriteCubicInflectionRoots(1, 0, 1, 0, t, s);
            }
            return 0 != coefficientD3 ? CubicType::QUADRATIC : CubicType::LINE_OR_POINT;
        }
    }
}
}
