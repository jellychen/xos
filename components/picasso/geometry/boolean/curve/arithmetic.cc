/**
 * @file arithmetic.cc
 * @brief Floating-point comparisons and winding state shared by the arrangement.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "arithmetic.h"
#include "../storage.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Check whether the coordinate magnitudes need a near-zero comparison.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @param epsilon Comparison tolerance at the working precision.
 * @return True when the magnitudes require a near-zero comparison.
 */
static bool ArgumentsDenormalized(float a, float b, int epsilon) {
    float denormalizedCheck = FLT_EPSILON * epsilon / 2;
    return fabsf(a) <= denormalizedCheck && fabsf(b) <= denormalizedCheck;
}

/*
 * from http://randomascii.wordpress.com/2012/02/25/comparing-floating-point-numbers-2012-edition/
 */

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @param epsilon Comparison tolerance at the working precision.
 * @param depsilon Tolerance for comparing double-precision coordinates.
 * @return Whether agreement within the selected ULP budget holds.
 */
static bool EqualUlps(float a, float b, int epsilon, int depsilon) {
    if (ArgumentsDenormalized(a, b, depsilon)) {
        return true;
    }
    int aBits = OrderedFloatBits(a);
    int bBits = OrderedFloatBits(b);

    /*
     * Find the difference in ULPs.
     */
    return aBits < bBits + epsilon && bBits < aBits + epsilon;
}

/**
 * @brief Test agreement within the selected ULP budget without a near-zero shortcut.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @param epsilon Comparison tolerance at the working precision.
 * @return Whether agreement within the selected ULP budget without a near-zero shortcut holds.
 */
static bool EqualUlpsNoNormalCheck(float a, float b, int epsilon) {
    int aBits = OrderedFloatBits(a);
    int bBits = OrderedFloatBits(b);

    /*
     * Find the difference in ULPs.
     */
    return aBits < bBits + epsilon && bBits < aBits + epsilon;
}

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @param epsilon Comparison tolerance at the working precision.
 * @param depsilon Tolerance for comparing double-precision coordinates.
 * @return Whether agreement within the selected ULP budget holds.
 */
static bool EqualUlpsPin(float a, float b, int epsilon, int depsilon) {
    if (!IsFinite(a, b)) {
        return false;
    }
    if (ArgumentsDenormalized(a, b, depsilon)) {
        return true;
    }
    int aBits = OrderedFloatBits(a);
    int bBits = OrderedFloatBits(b);

    /*
     * Find the difference in ULPs.
     */
    return aBits < bBits + epsilon && bBits < aBits + epsilon;
}

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @param epsilon Comparison tolerance at the working precision.
 * @return Whether agreement within the selected ULP budget holds.
 */
static bool DEqualUlps(float a, float b, int epsilon) {
    int aBits = OrderedFloatBits(a);
    int bBits = OrderedFloatBits(b);

    /*
     * Find the difference in ULPs.
     */
    return aBits < bBits + epsilon && bBits < aBits + epsilon;
}

/**
 * @brief Test separation within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @param epsilon Comparison tolerance at the working precision.
 * @return Whether separation within the selected ULP budget holds.
 */
static bool NotEqualUlps(float a, float b, int epsilon) {
    if (ArgumentsDenormalized(a, b, epsilon)) {
        return false;
    }
    int aBits = OrderedFloatBits(a);
    int bBits = OrderedFloatBits(b);

    /*
     * Find the difference in ULPs.
     */
    return aBits >= bBits + epsilon || bBits >= aBits + epsilon;
}

/**
 * @brief Test separation within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @param epsilon Comparison tolerance at the working precision.
 * @return Whether separation within the selected ULP budget holds.
 */
static bool NotEqualUlpsPin(float a, float b, int epsilon) {
    if (!IsFinite(a, b)) {
        return false;
    }
    if (ArgumentsDenormalized(a, b, epsilon)) {
        return false;
    }
    int aBits = OrderedFloatBits(a);
    int bBits = OrderedFloatBits(b);

    /*
     * Find the difference in ULPs.
     */
    return aBits >= bBits + epsilon || bBits >= aBits + epsilon;
}

/**
 * @brief Test separation within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @param epsilon Comparison tolerance at the working precision.
 * @return Whether separation within the selected ULP budget holds.
 */
static bool DNotEqualUlps(float a, float b, int epsilon) {
    int aBits = OrderedFloatBits(a);
    int bBits = OrderedFloatBits(b);

    /*
     * Find the difference in ULPs.
     */
    return aBits >= bBits + epsilon || bBits >= aBits + epsilon;
}

/**
 * @brief Order the coordinates with a margin in representable float steps.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @param epsilon Comparison tolerance at the working precision.
 * @return Whether the comparison holds at the requested precision.
 */
static bool LessUlps(float a, float b, int epsilon) {
    if (ArgumentsDenormalized(a, b, epsilon)) {
        return a <= b - FLT_EPSILON * epsilon;
    }
    int aBits = OrderedFloatBits(a);
    int bBits = OrderedFloatBits(b);

    /*
     * Find the difference in ULPs.
     */
    return aBits <= bBits - epsilon;
}

/**
 * @brief Order the coordinates with a margin in representable float steps.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @param epsilon Comparison tolerance at the working precision.
 * @return Whether the comparison holds at the requested precision.
 */
static bool LessOrEqualUlps(float a, float b, int epsilon) {
    if (ArgumentsDenormalized(a, b, epsilon)) {
        return a < b + FLT_EPSILON * epsilon;
    }
    int aBits = OrderedFloatBits(a);
    int bBits = OrderedFloatBits(b);

    /*
     * Find the difference in ULPs.
     */
    return aBits < bBits + epsilon;
}

/*
 * equality using the same error term as between
 */

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget holds.
 */
bool AlmostBequalUlps(float a, float b) {
    const int kUlpsEpsilon = 2;
    return EqualUlps(a, b, kUlpsEpsilon, kUlpsEpsilon);
}

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget holds.
 */
bool AlmostPequalUlps(float a, float b) {
    const int kUlpsEpsilon = 8;
    return EqualUlps(a, b, kUlpsEpsilon, kUlpsEpsilon);
}

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget holds.
 */
bool AlmostDequalUlps(float a, float b) {
    const int kUlpsEpsilon = 16;
    return DEqualUlps(a, b, kUlpsEpsilon);
}

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget holds.
 */
bool AlmostDequalUlps(double a, double b) {
    if (fabs(a) < kScalarMax && fabs(b) < kScalarMax) {
        return AlmostDequalUlps(DoubleToScalar(a), DoubleToScalar(b));
    }

    /*
     * We allow divide-by-zero here. It only happens if one of a,b is zero, and the other is NaN.
     * (Otherwise, we'd hit the condition above). Thus, if std::max returns 0, we compute NaN / 0,
     * which will produce NaN. The comparison will return false, which is the correct answer.
     */
    return IeeeDivide(fabs(a - b), std::max(fabs(a), fabs(b))) < FLT_EPSILON * 16;
}

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget holds.
 */
bool AlmostEqualUlps(float a, float b) {
    const int kUlpsEpsilon = 16;
    return EqualUlps(a, b, kUlpsEpsilon, kUlpsEpsilon);
}

/**
 * @brief Test agreement within the selected ULP budget without a near-zero shortcut.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget without a near-zero shortcut holds.
 */
bool AlmostEqualUlpsNoNormalCheck(float a, float b) {
    const int kUlpsEpsilon = 16;
    return EqualUlpsNoNormalCheck(a, b, kUlpsEpsilon);
}

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget holds.
 */
bool AlmostEqualUlpsPin(float a, float b) {
    const int kUlpsEpsilon = 16;
    return EqualUlpsPin(a, b, kUlpsEpsilon, kUlpsEpsilon);
}

/**
 * @brief Test separation within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether separation within the selected ULP budget holds.
 */
bool NotAlmostEqualUlps(float a, float b) {
    const int kUlpsEpsilon = 16;
    return NotEqualUlps(a, b, kUlpsEpsilon);
}

/**
 * @brief Test separation within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether separation within the selected ULP budget holds.
 */
bool NotAlmostEqualUlpsPin(float a, float b) {
    const int kUlpsEpsilon = 16;
    return NotEqualUlpsPin(a, b, kUlpsEpsilon);
}

/**
 * @brief Test separation within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether separation within the selected ULP budget holds.
 */
bool NotAlmostDequalUlps(float a, float b) {
    const int kUlpsEpsilon = 16;
    return DNotEqualUlps(a, b, kUlpsEpsilon);
}

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget holds.
 */
bool RoughlyEqualUlps(float a, float b) {
    const int kUlpsEpsilon       = 256;
    const int kDoubleUlpsEpsilon = 1024;
    return EqualUlps(a, b, kUlpsEpsilon, kDoubleUlpsEpsilon);
}

/**
 * @brief Test inclusion with a margin in representable float steps.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @param c Third scalar operand.
 * @return Whether inclusion with a margin in representable float steps holds.
 */
bool AlmostBetweenUlps(float a, float b, float c) {
    const int kUlpsEpsilon = 2;
    return a <= c ? LessOrEqualUlps(a, b, kUlpsEpsilon) && LessOrEqualUlps(b, c, kUlpsEpsilon)
                  : LessOrEqualUlps(b, a, kUlpsEpsilon) && LessOrEqualUlps(c, b, kUlpsEpsilon);
}

/**
 * @brief Order the coordinates with a margin in representable float steps.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether the comparison holds at the requested precision.
 */
bool AlmostLessUlps(float a, float b) {
    const int kUlpsEpsilon = 16;
    return LessUlps(a, b, kUlpsEpsilon);
}

/**
 * @brief Order the coordinates with a margin in representable float steps.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether the comparison holds at the requested precision.
 */
bool AlmostLessOrEqualUlps(float a, float b) {
    const int kUlpsEpsilon = 16;
    return LessOrEqualUlps(a, b, kUlpsEpsilon);
}

/**
 * @brief Measure the separation of two coordinates in representable float steps.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Distance in representable floating-point steps.
 */
int UlpsDistance(float a, float b) {
    int32_t floatIntA, floatIntB;
    memcpy(&floatIntA, &a, sizeof(int32_t));
    memcpy(&floatIntB, &b, sizeof(int32_t));

    /*
     * Different signs means they do not match.
     */
    if ((floatIntA < 0) != (floatIntB < 0)) {
        /*
         * Check for equality to make sure +0 == -0
         */
        return a == b ? 0 : kMaxS32;
    }

    /*
     * Find the difference in ULPs.
     */
    return TAbs(floatIntA - floatIntB);
}

/**
 * @brief Bind the contour root and storage to one operation.
 * @param head First node of the active chain.
 * @param allocator Storage retained until the operation ends.
 */
GraphGlobalState::GraphGlobalState(GraphContourHead* head, Arena* allocator)
    : allocator_(allocator),
      coincidence_(nullptr),
      contour_head_(head),
      nested_(0),
      winding_failed_(false),
      phase_(GraphPhase::INTERSECTING) {
}

}
