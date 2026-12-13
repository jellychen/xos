/**
 * @file arithmetic.h
 * @brief Floating-point comparisons and winding state shared by the arrangement.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_ARITHMETIC_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_ARITHMETIC_H

#include "../storage.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Bits retained from a winding count when testing interior membership.
 */
enum GraphMask {
    /**
     * @brief Keep every bit of the crossing count.
     */
    WINDING_FILL_MASK = -1,

    /**
     * @brief Discard every crossing contribution.
     */
    NO_FILL_MASK = 0,

    /**
     * @brief Keep only the crossing parity.
     */
    EVEN_ODD_FILL_MASK = 1
};
class Arena;
class GraphCoincidence;
class GraphContour;
class GraphContourHead;

/**
 * @brief Identifies the current stage of arrangement construction or traversal.
 */
enum class GraphPhase : char {
    /**
     * @brief Preserve the current traversal phase.
     */
    NO_CHANGE,

    /**
     * @brief Collect split parameters on both operands.
     */
    INTERSECTING,

    /**
     * @brief Follow live spans along the selected boundary.
     */
    WALKING,

    /**
     * @brief Recompute ambiguous crossing counts.
     */
    FIX_WINDING,
};

/**
 * @brief Shares the operation arena, contour chain and winding recovery state.
 */
class GraphGlobalState {
public:

    /**
     * @brief Bind the contour root and storage to one operation.
     * @param head First node of the active chain.
     * @param allocator Storage retained until the operation ends.
     */
    GraphGlobalState(GraphContourHead* head, Arena* allocator);

    /**
     * @brief Flags used to classify graph global state state.
     */
    enum {
        /**
         * @brief Bound the number of seed rays at an ambiguous junction.
         */
        MAX_WINDING_TRIES = 10
    };

    /**
     * @brief Check whether refinement inserted a new graph span.
     * @return True when this pass allocated a split location.
     */
    bool AllocatedOpSpan() const {
        return allocated_op_span_;
    }

    /**
     * @brief Read the arena owning all graph nodes.
     * @return Borrowed arena owning all graph nodes within this operation.
     */
    Arena* Allocator() {
        return allocator_;
    }

    /**
     * @brief Increment the nested.
     */
    void BumpNested() {
        ++nested_;
    }

    /**
     * @brief Clear the nested.
     */
    void ClearNested() {
        nested_ = 0;
    }

    /**
     * @brief Read the registry of overlapping intervals.
     * @return Borrowed registry of overlapping intervals within this operation.
     */
    GraphCoincidence* Coincidence() {
        return coincidence_;
    }

    /**
     * @brief Read the first contour in the sweep.
     * @return Borrowed first contour in the sweep within this operation.
     */
    GraphContourHead* ContourHead() {
        return contour_head_;
    }

    /**
     * @brief Read the current overlap search depth.
     * @return Number of active levels in the overlap search.
     */
    int Nested() const {
        return nested_;
    }

    /**
     * @brief Read the current processing stage.
     * @return Current processing stage.
     */
    GraphPhase Phase() const {
        return phase_;
    }

    /**
     * @brief Reset the allocated operation span flag.
     */
    void ResetAllocatedOpSpan() {
        allocated_op_span_ = false;
    }

    /**
     * @brief Record the allocated operation span flag.
     */
    void SetAllocatedOpSpan() {
        allocated_op_span_ = true;
    }

    /**
     * @brief Record the registry of overlapping intervals.
     * @param coincidence Shared registry of overlapping segments.
     */
    void SetCoincidence(GraphCoincidence* coincidence) {
        coincidence_ = coincidence;
    }

    /**
     * @brief Record the first contour in the sweep.
     * @param contourHead First contour in the current arrangement.
     */
    void SetContourHead(GraphContourHead* contourHead) {
        contour_head_ = contourHead;
    }

    /**
     * @brief Record the current processing stage.
     * @param phase Next stage of graph construction.
     */
    void SetPhase(GraphPhase phase) {
        if (GraphPhase::NO_CHANGE == phase) {
            return;
        }

        phase_ = phase;
    }

    /*
     * called in very rare cases where angles are sorted incorrectly -- signfies op will fail
     */

    /**
     * @brief Record that the winding count could not be recovered.
     */
    void SetWindingFailed() {
        winding_failed_ = true;
    }

    /**
     * @brief Check whether all winding probes failed to resolve the initial count.
     * @return True when the operation exhausted its winding probes.
     */
    bool WindingFailed() const {
        return winding_failed_;
    }

private:

    /**
     * @brief Arena that owns nodes until this operation finishes.
     */
    Arena* allocator_;

    /**
     * @brief Overlap records shared by the active contour graph.
     */
    GraphCoincidence* coincidence_;

    /**
     * @brief First contour in the active sweep.
     */
    GraphContourHead* contour_head_;

    /**
     * @brief Current nesting level of the overlap search.
     */
    int nested_;

    /**
     * @brief Whether the current pass inserted a new split location.
     */
    bool allocated_op_span_;

    /**
     * @brief Whether winding initialization exhausted its recovery attempts.
     */
    bool winding_failed_;

    /**
     * @brief Current stage of graph construction or traversal.
     */
    GraphPhase phase_;
};

/*
 * Use Almost Equal when comparing coordinates. Use epsilon to compare T values.
 */

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget holds.
 */
bool AlmostEqualUlps(float a, float b);

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget holds.
 */
inline bool AlmostEqualUlps(double a, double b) {
    return AlmostEqualUlps(DoubleToScalar(a), DoubleToScalar(b));
}

/**
 * @brief Test agreement within the selected ULP budget without a near-zero shortcut.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget without a near-zero shortcut holds.
 */
bool AlmostEqualUlpsNoNormalCheck(float a, float b);

/**
 * @brief Test agreement within the selected ULP budget without a near-zero shortcut.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget without a near-zero shortcut holds.
 */
inline bool AlmostEqualUlpsNoNormalCheck(double a, double b) {
    return AlmostEqualUlpsNoNormalCheck(DoubleToScalar(a), DoubleToScalar(b));
}

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget holds.
 */
bool AlmostEqualUlpsPin(float a, float b);

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget holds.
 */
inline bool AlmostEqualUlpsPin(double a, double b) {
    return AlmostEqualUlpsPin(DoubleToScalar(a), DoubleToScalar(b));
}

/*
 * Use Almost Dequal when comparing should not special case denormalized values.
 */

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget holds.
 */
bool AlmostDequalUlps(float a, float b);

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget holds.
 */
bool AlmostDequalUlps(double a, double b);

/**
 * @brief Test separation within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether separation within the selected ULP budget holds.
 */
bool NotAlmostEqualUlps(float a, float b);

/**
 * @brief Test separation within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether separation within the selected ULP budget holds.
 */
inline bool NotAlmostEqualUlps(double a, double b) {
    return NotAlmostEqualUlps(DoubleToScalar(a), DoubleToScalar(b));
}

/**
 * @brief Test separation within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether separation within the selected ULP budget holds.
 */
bool NotAlmostEqualUlpsPin(float a, float b);

/**
 * @brief Test separation within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether separation within the selected ULP budget holds.
 */
inline bool NotAlmostEqualUlpsPin(double a, double b) {
    return NotAlmostEqualUlpsPin(DoubleToScalar(a), DoubleToScalar(b));
}

/**
 * @brief Test separation within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether separation within the selected ULP budget holds.
 */
bool NotAlmostDequalUlps(float a, float b);

/**
 * @brief Test separation within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether separation within the selected ULP budget holds.
 */
inline bool NotAlmostDequalUlps(double a, double b) {
    return NotAlmostDequalUlps(DoubleToScalar(a), DoubleToScalar(b));
}

/*
 * Use Almost Bequal when comparing coordinates in conjunction with between.
 */

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget holds.
 */
bool AlmostBequalUlps(float a, float b);

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget holds.
 */
inline bool AlmostBequalUlps(double a, double b) {
    return AlmostBequalUlps(DoubleToScalar(a), DoubleToScalar(b));
}

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget holds.
 */
bool AlmostPequalUlps(float a, float b);

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget holds.
 */
inline bool AlmostPequalUlps(double a, double b) {
    return AlmostPequalUlps(DoubleToScalar(a), DoubleToScalar(b));
}

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget holds.
 */
bool RoughlyEqualUlps(float a, float b);

/**
 * @brief Test agreement within the selected ULP budget.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether agreement within the selected ULP budget holds.
 */
inline bool RoughlyEqualUlps(double a, double b) {
    return RoughlyEqualUlps(DoubleToScalar(a), DoubleToScalar(b));
}

/**
 * @brief Order the coordinates with a margin in representable float steps.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether the comparison holds at the requested precision.
 */
bool AlmostLessUlps(float a, float b);

/**
 * @brief Order the coordinates with a margin in representable float steps.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether the comparison holds at the requested precision.
 */
inline bool AlmostLessUlps(double a, double b) {
    return AlmostLessUlps(DoubleToScalar(a), DoubleToScalar(b));
}

/**
 * @brief Order the coordinates with a margin in representable float steps.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether the comparison holds at the requested precision.
 */
bool AlmostLessOrEqualUlps(float a, float b);

/**
 * @brief Order the coordinates with a margin in representable float steps.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Whether the comparison holds at the requested precision.
 */
inline bool AlmostLessOrEqualUlps(double a, double b) {
    return AlmostLessOrEqualUlps(DoubleToScalar(a), DoubleToScalar(b));
}

/**
 * @brief Test inclusion with a margin in representable float steps.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @param c Third scalar operand.
 * @return Whether inclusion with a margin in representable float steps holds.
 */
bool AlmostBetweenUlps(float a, float b, float c);

/**
 * @brief Test inclusion with a margin in representable float steps.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @param c Third scalar operand.
 * @return Whether inclusion with a margin in representable float steps holds.
 */
inline bool AlmostBetweenUlps(double a, double b, double c) {
    return AlmostBetweenUlps(DoubleToScalar(a), DoubleToScalar(b), DoubleToScalar(c));
}

/**
 * @brief Measure the separation of two coordinates in representable float steps.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Distance in representable floating-point steps.
 */
int UlpsDistance(float a, float b);

/**
 * @brief Measure the separation of two coordinates in representable float steps.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return Distance in representable floating-point steps.
 */
inline int UlpsDistance(double a, double b) {
    return UlpsDistance(DoubleToScalar(a), DoubleToScalar(b));
}

/*
 * FLT_EPSILON == 1.19209290E-07 == 1 / (2 ^ 23)
 * DBL_EPSILON == 2.22045e-16
 */
inline constexpr double kFltEpsilonHalf         = FLT_EPSILON / 2;
inline constexpr double kFltEpsilonDouble       = FLT_EPSILON * 2;
inline constexpr double kFltEpsilonOrderableErr = FLT_EPSILON * 16;
inline constexpr double kFltEpsilonSquared      = FLT_EPSILON * FLT_EPSILON;

/*
 * Use a compile-time constant for kFltEpsilonSqrt to avoid initializers.
 * A 17 digit constant guarantees exact results.
 */

/*
 * sqrt(FLT_EPSILON);
 */
inline constexpr double kFltEpsilonSqrt         = 0.00034526697709225118;
inline constexpr double kFltEpsilonInverse      = 1 / FLT_EPSILON;
inline constexpr double kDblEpsilonErr          = DBL_EPSILON * 4;
inline constexpr double kDblEpsilonSubdivideErr = DBL_EPSILON * 16;
inline constexpr double kRoughEpsilon           = FLT_EPSILON * 64;
inline constexpr double kMoreRoughEpsilon       = FLT_EPSILON * 256;
inline constexpr double kBumpEpsilon            = FLT_EPSILON * 4096;

/**
 * @brief Recognize a parameter at either endpoint of the unit interval.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the parameter is zero or one.
 */
inline bool ZeroOrOne(double x) {
    return x == 0 || x == 1;
}

/**
 * @brief Test whether the value is zero at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is zero at single-precision tolerance.
 */
inline bool ApproximatelyZero(double x) {
    return fabs(x) < FLT_EPSILON;
}

/**
 * @brief Test whether the value is zero at double-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is zero at double-precision tolerance.
 */
inline bool PreciselyZero(double x) {
    return fabs(x) < kDblEpsilonErr;
}

/**
 * @brief Test whether the value is subdivide zero at double-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is subdivide zero at double-precision tolerance.
 */
inline bool PreciselySubdivideZero(double x) {
    return fabs(x) < kDblEpsilonSubdivideErr;
}

/**
 * @brief Test whether the value is zero at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is zero at single-precision tolerance.
 */
inline bool ApproximatelyZero(float x) {
    return fabs(x) < FLT_EPSILON;
}

/**
 * @brief Test whether the value is near zero at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is near zero at single-precision tolerance.
 */
inline bool ApproximatelyZeroHalf(double x) {
    return fabs(x) < kFltEpsilonHalf;
}

/**
 * @brief Test whether the value is zero at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is zero at single-precision tolerance.
 */
inline bool ApproximatelyZeroDouble(double x) {
    return fabs(x) < kFltEpsilonDouble;
}

/**
 * @brief Test whether the value is zero at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is zero at single-precision tolerance.
 */
inline bool ApproximatelyZeroOrderable(double x) {
    return fabs(x) < kFltEpsilonOrderableErr;
}

/**
 * @brief Test whether the value is near zero in squared units at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is near zero in squared units at single-precision tolerance.
 */
inline bool ApproximatelyZeroSquared(double x) {
    return fabs(x) < kFltEpsilonSquared;
}

/**
 * @brief Test whether the value is near zero at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is near zero at single-precision tolerance.
 */
inline bool ApproximatelyZeroSqrt(double x) {
    return fabs(x) < kFltEpsilonSqrt;
}

/**
 * @brief Test whether the value is zero at coarse tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is zero at coarse tolerance.
 */
inline bool RoughlyZero(double x) {
    return fabs(x) < kRoughEpsilon;
}

/**
 * @brief Test whether the value is near zero in reciprocal units at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is near zero in reciprocal units at single-precision tolerance.
 */
inline bool ApproximatelyZeroInverse(double x) {
    return fabs(x) > kFltEpsilonInverse;
}

/**
 * @brief Test whether the value is negligible relative to the reference at single-precision
 *     tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the value is negligible relative to the reference at single-precision
 *     tolerance.
 */
inline bool ApproximatelyZeroWhenComparedTo(double x, double y) {
    return x == 0 || fabs(x) < fabs(y * FLT_EPSILON);
}

/**
 * @brief Test whether the value is negligible relative to the reference at double-precision
 *     tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the value is negligible relative to the reference at double-precision
 *     tolerance.
 */
inline bool PreciselyZeroWhenComparedTo(double x, double y) {
    return x == 0 || fabs(x) < fabs(y * DBL_EPSILON);
}

/**
 * @brief Test whether the value is negligible relative to the reference at coarse tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the value is negligible relative to the reference at coarse tolerance.
 */
inline bool RoughlyZeroWhenComparedTo(double x, double y) {
    return x == 0 || fabs(x) < fabs(y * kRoughEpsilon);
}

/*
 * Use this for comparing Ts in the range of 0 to 1. For general numbers (larger and smaller) use
 * AlmostEqualUlps instead.
 */

/**
 * @brief Test whether the operands are equal at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the operands are equal at single-precision tolerance.
 */
inline bool ApproximatelyEqual(double x, double y) {
    return ApproximatelyZero(x - y);
}

/**
 * @brief Test whether the operands are equal at double-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the operands are equal at double-precision tolerance.
 */
inline bool PreciselyEqual(double x, double y) {
    return PreciselyZero(x - y);
}

/**
 * @brief Test whether the value is subdivide equal at double-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the value is subdivide equal at double-precision tolerance.
 */
inline bool PreciselySubdivideEqual(double x, double y) {
    return PreciselySubdivideZero(x - y);
}

/**
 * @brief Test whether the operands are equal at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the operands are equal at single-precision tolerance.
 */
inline bool ApproximatelyEqualHalf(double x, double y) {
    return ApproximatelyZeroHalf(x - y);
}

/**
 * @brief Test whether the operands are equal at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the operands are equal at single-precision tolerance.
 */
inline bool ApproximatelyEqualDouble(double x, double y) {
    return ApproximatelyZeroDouble(x - y);
}

/**
 * @brief Test whether the operands are equal at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the operands are equal at single-precision tolerance.
 */
inline bool ApproximatelyEqualOrderable(double x, double y) {
    return ApproximatelyZeroOrderable(x - y);
}

/**
 * @brief Test whether the operands are equal in squared units at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the operands are equal in squared units at single-precision tolerance.
 */
inline bool ApproximatelyEqualSquared(double x, double y) {
    return ApproximatelyEqual(x, y);
}

/**
 * @brief Test whether the value is greater at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the value is greater at single-precision tolerance.
 */
inline bool ApproximatelyGreater(double x, double y) {
    return x - FLT_EPSILON >= y;
}

/**
 * @brief Test whether the value is greater at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the value is greater at single-precision tolerance.
 */
inline bool ApproximatelyGreaterDouble(double x, double y) {
    return x - kFltEpsilonDouble >= y;
}

/**
 * @brief Test whether the value is greater at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the value is greater at single-precision tolerance.
 */
inline bool ApproximatelyGreaterOrderable(double x, double y) {
    return x - kFltEpsilonOrderableErr >= y;
}

/**
 * @brief Test whether the value is greater or equal at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the value is greater or equal at single-precision tolerance.
 */
inline bool ApproximatelyGreaterOrEqual(double x, double y) {
    return x + FLT_EPSILON > y;
}

/**
 * @brief Test whether the value is greater or equal at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the value is greater or equal at single-precision tolerance.
 */
inline bool ApproximatelyGreaterOrEqualDouble(double x, double y) {
    return x + kFltEpsilonDouble > y;
}

/**
 * @brief Test whether the value is greater or equal at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the value is greater or equal at single-precision tolerance.
 */
inline bool ApproximatelyGreaterOrEqualOrderable(double x, double y) {
    return x + kFltEpsilonOrderableErr > y;
}

/**
 * @brief Test whether the value is less at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the value is less at single-precision tolerance.
 */
inline bool ApproximatelyLesser(double x, double y) {
    return x + FLT_EPSILON <= y;
}

/**
 * @brief Test whether the value is less at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the value is less at single-precision tolerance.
 */
inline bool ApproximatelyLesserDouble(double x, double y) {
    return x + kFltEpsilonDouble <= y;
}

/**
 * @brief Test whether the value is less at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the value is less at single-precision tolerance.
 */
inline bool ApproximatelyLesserOrderable(double x, double y) {
    return x + kFltEpsilonOrderableErr <= y;
}

/**
 * @brief Test whether the value is less or equal at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the value is less or equal at single-precision tolerance.
 */
inline bool ApproximatelyLesserOrEqual(double x, double y) {
    return x - FLT_EPSILON < y;
}

/**
 * @brief Test whether the value is less or equal at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the value is less or equal at single-precision tolerance.
 */
inline bool ApproximatelyLesserOrEqualDouble(double x, double y) {
    return x - kFltEpsilonDouble < y;
}

/**
 * @brief Test whether the value is less or equal at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the value is less or equal at single-precision tolerance.
 */
inline bool ApproximatelyLesserOrEqualOrderable(double x, double y) {
    return x - kFltEpsilonOrderableErr < y;
}

/**
 * @brief Test whether the value is greater than one at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is greater than one at single-precision tolerance.
 */
inline bool ApproximatelyGreaterThanOne(double x) {
    return x > 1 - FLT_EPSILON;
}

/**
 * @brief Test whether the value is greater than one at double-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is greater than one at double-precision tolerance.
 */
inline bool PreciselyGreaterThanOne(double x) {
    return x > 1 - kDblEpsilonErr;
}

/**
 * @brief Test whether the value is less than zero at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is less than zero at single-precision tolerance.
 */
inline bool ApproximatelyLessThanZero(double x) {
    return x < FLT_EPSILON;
}

/**
 * @brief Test whether the value is less than zero at double-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is less than zero at double-precision tolerance.
 */
inline bool PreciselyLessThanZero(double x) {
    return x < kDblEpsilonErr;
}

/**
 * @brief Test whether the value is negative at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is negative at single-precision tolerance.
 */
inline bool ApproximatelyNegative(double x) {
    return x < FLT_EPSILON;
}

/**
 * @brief Test whether the value is negative at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is negative at single-precision tolerance.
 */
inline bool ApproximatelyNegativeOrderable(double x) {
    return x < kFltEpsilonOrderableErr;
}

/**
 * @brief Test whether the value is negative at double-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is negative at double-precision tolerance.
 */
inline bool PreciselyNegative(double x) {
    return x < kDblEpsilonErr;
}

/**
 * @brief Test whether the value is one or less at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is one or less at single-precision tolerance.
 */
inline bool ApproximatelyOneOrLess(double x) {
    return x < 1 + FLT_EPSILON;
}

/**
 * @brief Test whether the value is one or less at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is one or less at single-precision tolerance.
 */
inline bool ApproximatelyOneOrLessDouble(double x) {
    return x < 1 + kFltEpsilonDouble;
}

/**
 * @brief Test whether the value is positive at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is positive at single-precision tolerance.
 */
inline bool ApproximatelyPositive(double x) {
    return x > -FLT_EPSILON;
}

/**
 * @brief Test whether the value is positive squared at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is positive squared at single-precision tolerance.
 */
inline bool ApproximatelyPositiveSquared(double x) {
    return x > -(kFltEpsilonSquared);
}

/**
 * @brief Test whether the value is nonnegative at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is nonnegative at single-precision tolerance.
 */
inline bool ApproximatelyZeroOrMore(double x) {
    return x > -FLT_EPSILON;
}

/**
 * @brief Test whether the value is nonnegative at single-precision tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is nonnegative at single-precision tolerance.
 */
inline bool ApproximatelyZeroOrMoreDouble(double x) {
    return x > -kFltEpsilonDouble;
}

/**
 * @brief Test interval inclusion at single-precision tolerance.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @param c Third scalar operand.
 * @return Whether interval inclusion at single-precision tolerance holds.
 */
inline bool ApproximatelyBetweenOrderable(double a, double b, double c) {
    return a <= c ? ApproximatelyNegativeOrderable(a - b) && ApproximatelyNegativeOrderable(b - c)
                  : ApproximatelyNegativeOrderable(b - a) && ApproximatelyNegativeOrderable(c - b);
}

/**
 * @brief Test interval inclusion at single-precision tolerance.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @param c Third scalar operand.
 * @return Whether interval inclusion at single-precision tolerance holds.
 */
inline bool ApproximatelyBetween(double a, double b, double c) {
    return a <= c ? ApproximatelyNegative(a - b) && ApproximatelyNegative(b - c)
                  : ApproximatelyNegative(b - a) && ApproximatelyNegative(c - b);
}

/**
 * @brief Test interval inclusion at double-precision tolerance.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @param c Third scalar operand.
 * @return Whether interval inclusion at double-precision tolerance holds.
 */
inline bool PreciselyBetween(double a, double b, double c) {
    return a <= c ? PreciselyNegative(a - b) && PreciselyNegative(b - c)
                  : PreciselyNegative(b - a) && PreciselyNegative(c - b);
}

/*
 * returns true if (a <= b <= c) || (a >= b >= c)
 */

/**
 * @brief Test interval membership regardless of the order of the endpoints.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @param c Third scalar operand.
 * @return True when the middle value is within the endpoint range.
 */
inline bool Between(double a, double b, double c) {
    return (a - b) * (c - b) <= 0;
}

/**
 * @brief Test whether the operands are equal at coarse tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the operands are equal at coarse tolerance.
 */
inline bool RoughlyEqual(double x, double y) {
    return fabs(x - y) < kRoughEpsilon;
}

/**
 * @brief Test whether the value is negative at coarse tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @return True when the value is negative at coarse tolerance.
 */
inline bool RoughlyNegative(double x) {
    return x < kRoughEpsilon;
}

/**
 * @brief Test interval inclusion at coarse tolerance.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @param c Third scalar operand.
 * @return Whether interval inclusion at coarse tolerance holds.
 */
inline bool RoughlyBetween(double a, double b, double c) {
    return a <= c ? RoughlyNegative(a - b) && RoughlyNegative(b - c)
                  : RoughlyNegative(b - a) && RoughlyNegative(c - b);
}

/**
 * @brief Test whether the operands are equal at extended tolerance.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return True when the operands are equal at extended tolerance.
 */
inline bool MoreRoughlyEqual(double x, double y) {
    return fabs(x - y) < kMoreRoughEpsilon;
}

/**
 * @brief Select a polynomial command from its control count.
 * @param points Control sequence in path order.
 * @return Command matching the supplied degree.
 */
inline ContourPath::Verb GraphPointsToVerb(int points) {
    int verb = (1 << points) >> 1;
    return (ContourPath::Verb)verb;
}

/**
 * @brief Count the controls following the implicit start of an edge.
 * @param verb Command selecting the curve degree and storage layout.
 * @return Number of additional controls after the initial point.
 */
inline int GraphVerbToPoints(ContourPath::Verb verb) {
    int points = (int)verb - (((int)verb + 1) >> 2);
    return points;
}

/**
 * @brief Interpolate the endpoints using double-precision arithmetic.
 * @param coefficientA Polynomial coefficient A.
 * @param coefficientB Polynomial coefficient B.
 * @param t Normalized curve parameter.
 * @return Interpolated scalar at the requested fraction.
 */
inline double DInterp(double coefficientA, double coefficientB, double t) {
    return coefficientA + (coefficientB - coefficientA) * t;
}

/*
 * Returns -1 if negative, 0 if zero, 1 if positive
 */

/**
 * @brief Classify a signed displacement about zero.
 * @param x Horizontal coordinate or scalar component.
 * @return Minus one, zero or one according to the sign.
 */
inline int DSign(double x) {
    return (x > 0) - (x < 0);
}

/*
 * Returns 0 if negative, 1 if zero, 2 if positive
 */

/**
 * @brief Map negative, zero and positive values to consecutive side indices.
 * @param x Horizontal coordinate or scalar component.
 * @return Zero, one or two in increasing sign order.
 */
inline int SideIndex(double x) {
    return (x > 0) + (x >= 0);
}

/*
 * Returns 1 if negative, 2 if zero, 4 if positive
 */

/**
 * @brief Encode the sign as one bit in a three-way orientation mask.
 * @param x Horizontal coordinate or scalar component.
 * @return One for negative, two for zero or four for positive.
 */
inline int DSideBit(double x) {
    return 1 << SideIndex(x);
}

/**
 * @brief Clamp a candidate parameter to the closed unit interval.
 * @param t Normalized curve parameter.
 * @return Parameter between zero and one inclusive.
 */
inline double PinT(double t) {
    return PreciselyLessThanZero(t) ? 0 : PreciselyGreaterThanOne(t) ? 1 : t;
}

}

#endif
