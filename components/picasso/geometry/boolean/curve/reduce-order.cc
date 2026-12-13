/**
 * @file reduce-order.cc
 * @brief Reduce degenerate controls without changing the represented boundary.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "reduce-order.h"
#include "../storage.h"
#include "arithmetic.h"
#include "point.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Choose the lowest polynomial degree preserving the curve.
 * @param line Directed line used for projection or intersection.
 * @return Degree of the reduced polynomial.
 */
int ReduceOrder::Reduce(const DLine& line) {
    line_[0]      = line[0];
    int different = line[0] != line[1];
    line_[1]      = line[different];
    return 1 + different;
}

/**
 * @brief Test the line pair for collinear overlap.
 * @param quad Quadratic controls in path order.
 * @param reduction Destination for the lower-degree representation.
 * @return Number of accepted contacts.
 */
static int CoincidentLine(const DQuad& quad, DQuad& reduction) {
    reduction[0] = reduction[1] = quad[0];
    return 1;
}

/**
 * @brief Distinguish a single point from a nonzero straight edge.
 * @param reduction Destination for the lower-degree representation.
 * @return Number of distinct controls after reduction.
 */
static int ReductionLineCount(const DQuad& reduction) {
    return 1 + !reduction[0].ApproximatelyEqual(reduction[1]);
}

/**
 * @brief Restrict a vertical line to the requested range.
 * @param quad Quadratic controls in path order.
 * @param reduction Destination for the lower-degree representation.
 * @return Number of accepted contacts.
 */
static int VerticalLine(const DQuad& quad, DQuad& reduction) {
    reduction[0] = quad[0];
    reduction[1] = quad[2];
    return ReductionLineCount(reduction);
}

/**
 * @brief Restrict a horizontal line to the requested range.
 * @param quad Quadratic controls in path order.
 * @param reduction Destination for the lower-degree representation.
 * @return Number of accepted contacts.
 */
static int HorizontalLine(const DQuad& quad, DQuad& reduction) {
    reduction[0] = quad[0];
    reduction[1] = quad[2];
    return ReductionLineCount(reduction);
}

/**
 * @brief Test whether the control polygon can be replaced by its chord.
 * @param quad Quadratic controls in path order.
 * @param reduction Destination for the lower-degree representation.
 * @return Degree after testing for collinearity.
 */
static int CheckLinear(const DQuad& quad, DQuad& reduction) {
    if (!quad.IsLinear(0, 2)) {
        return 0;
    }

    /*
     * four are colinear: return line formed by outside
     */
    reduction[0] = quad[0];
    reduction[1] = quad[2];
    return ReductionLineCount(reduction);
}

/*
 * reduce to a quadratic or smaller
 * look for identical points
 * look for all four points in a line
 * note that three points in a line doesn't simplify a cubic
 * look for approximation with single quadratic
 * save approximation with multiple quadratics for later
 */

/**
 * @brief Choose the lowest polynomial degree preserving the curve.
 * @param quad Quadratic controls in path order.
 * @return Degree of the reduced polynomial.
 */
int ReduceOrder::Reduce(const DQuad& quad) {
    int index, minX, minY;
    int minXSet, minYSet;
    minX = minY = 0;
    minXSet = minYSet = 0;
    for (index = 1; index < 3; ++index) {
        if (quad[minX].x_ > quad[index].x_) {
            minX = index;
        }
        if (quad[minY].y_ > quad[index].y_) {
            minY = index;
        }
    }
    for (index = 0; index < 3; ++index) {
        if (AlmostEqualUlps(quad[index].x_, quad[minX].x_)) {
            minXSet |= 1 << index;
        }
        if (AlmostEqualUlps(quad[index].y_, quad[minY].y_)) {
            minYSet |= 1 << index;
        }
    }

    /*
     * test for degenerate
     */
    if ((minXSet & 0x05) == 0x5 && (minYSet & 0x05) == 0x5) {
        /*
         * this quad starts and ends at the same place, so never contributes
         * to the fill
         */
        return CoincidentLine(quad, quad_);
    }

    /*
     * test for vertical line
     */
    if (minXSet == 0x7) {
        return VerticalLine(quad, quad_);
    }

    /*
     * test for horizontal line
     */
    if (minYSet == 0x7) {
        return HorizontalLine(quad, quad_);
    }
    int result = CheckLinear(quad, quad_);
    if (result) {
        return result;
    }
    quad_ = quad;
    return 3;
}

/**
 * @brief Test the line pair for collinear overlap.
 * @param cubic Cubic controls in path order.
 * @param reduction Destination for the lower-degree representation.
 * @return Number of accepted contacts.
 */
static int CoincidentLine(const DCubic& cubic, DCubic& reduction) {
    reduction[0] = reduction[1] = cubic[0];
    return 1;
}

/**
 * @brief Distinguish a single point from a nonzero straight edge.
 * @param reduction Destination for the lower-degree representation.
 * @return Number of distinct controls after reduction.
 */
static int ReductionLineCount(const DCubic& reduction) {
    return 1 + !reduction[0].ApproximatelyEqual(reduction[1]);
}

/**
 * @brief Restrict a vertical line to the requested range.
 * @param cubic Cubic controls in path order.
 * @param reduction Destination for the lower-degree representation.
 * @return Number of accepted contacts.
 */
static int VerticalLine(const DCubic& cubic, DCubic& reduction) {
    reduction[0] = cubic[0];
    reduction[1] = cubic[3];
    return ReductionLineCount(reduction);
}

/**
 * @brief Restrict a horizontal line to the requested range.
 * @param cubic Cubic controls in path order.
 * @param reduction Destination for the lower-degree representation.
 * @return Number of accepted contacts.
 */
static int HorizontalLine(const DCubic& cubic, DCubic& reduction) {
    reduction[0] = cubic[0];
    reduction[1] = cubic[3];
    return ReductionLineCount(reduction);
}

/*
 * check to see if it is a quadratic or a line
 */

/**
 * @brief Test whether the cubic can be represented by a quadratic.
 * @param cubic Cubic controls in path order.
 * @param reduction Destination for the lower-degree representation.
 * @return Degree retained after the quadratic test.
 */
static int CheckQuadratic(const DCubic& cubic, DCubic& reduction) {
    double dx10   = cubic[1].x_ - cubic[0].x_;
    double dx23   = cubic[2].x_ - cubic[3].x_;
    double midX   = cubic[0].x_ + dx10 * 3 / 2;
    double sideAx = midX - cubic[3].x_;
    double sideBx = dx23 * 3 / 2;
    if (ApproximatelyZero(sideAx) ? !ApproximatelyEqual(sideAx, sideBx)
                                  : !AlmostEqualUlpsPin(sideAx, sideBx)) {
        return 0;
    }
    double dy10   = cubic[1].y_ - cubic[0].y_;
    double dy23   = cubic[2].y_ - cubic[3].y_;
    double midY   = cubic[0].y_ + dy10 * 3 / 2;
    double sideAy = midY - cubic[3].y_;
    double sideBy = dy23 * 3 / 2;
    if (ApproximatelyZero(sideAy) ? !ApproximatelyEqual(sideAy, sideBy)
                                  : !AlmostEqualUlpsPin(sideAy, sideBy)) {
        return 0;
    }
    reduction[0]    = cubic[0];
    reduction[1].x_ = midX;
    reduction[1].y_ = midY;
    reduction[2]    = cubic[3];
    return 3;
}

/**
 * @brief Test whether the control polygon can be replaced by its chord.
 * @param cubic Cubic controls in path order.
 * @param reduction Destination for the lower-degree representation.
 * @return Degree after testing for collinearity.
 */
static int CheckLinear(const DCubic& cubic, DCubic& reduction) {
    if (!cubic.IsLinear(0, 3)) {
        return 0;
    }

    /*
     * four are colinear: return line formed by outside
     */
    reduction[0] = cubic[0];
    reduction[1] = cubic[3];
    return ReductionLineCount(reduction);
}

/*
 * food for thought:
 * http://objectmix.com/graphics/132906-fast-precision-driven-cubic-quadratic-piecewise-degree-reduction-algos-2-a.html
 *
 * Given points c1, c2, c3 and c4 of a cubic Bezier, the points of the
 * corresponding quadratic Bezier are (given in convex combinations of
 * points):
 *
 * q1 = (11/13)c1 + (3/13)c2 -(3/13)c3 + (2/13)c4
 * q2 = -c1 + (3/2)c2 + (3/2)c3 - c4
 * q3 = (2/13)c1 - (3/13)c2 + (3/13)c3 + (11/13)c4
 *
 * Of course, this curve does not interpolate the end-points, but it would
 * be interesting to see the behaviour of such a curve in an applet.
 *
 * --
 * Kalle Rutanen
 * http://kaba.hilvi.org
 */

/*
 * reduce to a quadratic or smaller
 * look for identical points
 * look for all four points in a line
 * note that three points in a line doesn't simplify a cubic
 * look for approximation with single quadratic
 * save approximation with multiple quadratics for later
 */

/**
 * @brief Choose the lowest polynomial degree preserving the curve.
 * @param cubic Cubic controls in path order.
 * @param allowQuadratics Whether reduction may emit a quadratic.
 * @return Degree of the reduced polynomial.
 */
int ReduceOrder::Reduce(const DCubic& cubic, Quadratics allowQuadratics) {
    int index, minX, minY;
    int minXSet, minYSet;
    minX = minY = 0;
    minXSet = minYSet = 0;
    for (index = 1; index < 4; ++index) {
        if (cubic[minX].x_ > cubic[index].x_) {
            minX = index;
        }
        if (cubic[minY].y_ > cubic[index].y_) {
            minY = index;
        }
    }
    for (index = 0; index < 4; ++index) {
        double cx    = cubic[index].x_;
        double cy    = cubic[index].y_;
        double denom = std::max(
            fabs(cx), std::max(fabs(cy), std::max(fabs(cubic[minX].x_), fabs(cubic[minY].y_))));
        if (denom == 0) {
            minXSet |= 1 << index;
            minYSet |= 1 << index;
            continue;
        }
        double inv = 1 / denom;
        if (ApproximatelyEqualHalf(cx * inv, cubic[minX].x_ * inv)) {
            minXSet |= 1 << index;
        }
        if (ApproximatelyEqualHalf(cy * inv, cubic[minY].y_ * inv)) {
            minYSet |= 1 << index;
        }
    }

    /*
     * test for vertical line
     */
    if (minXSet == 0xF) {
        if (minYSet == 0xF) {
            return CoincidentLine(cubic, cubic_);
        }
        return VerticalLine(cubic, cubic_);
    }

    /*
     * test for horizontal line
     */
    if (minYSet == 0xF) {
        return HorizontalLine(cubic, cubic_);
    }
    int result = CheckLinear(cubic, cubic_);
    if (result) {
        return result;
    }
    if (allowQuadratics == ReduceOrder::ALLOW_QUADRATICS &&
        (result = CheckQuadratic(cubic, cubic_))) {
        return result;
    }
    cubic_ = cubic;
    return 4;
}

/**
 * @brief Access the polynomial quadratic representation.
 * @param a Source control sequence.
 * @param reducePts Destination for the reduced control sequence.
 * @return Three controls of the polynomial quadratic.
 */
ContourPath::Verb ReduceOrder::Quad(const FloatPoint a[3], FloatPoint* reducePts) {
    DQuad quad;
    quad.Set(a);
    ReduceOrder reducer;
    int         order = reducer.Reduce(quad);

    /*
     * quad became line
     */
    if (order == 2) {
        for (int index = 0; index < order; ++index) {
            *reducePts++ = reducer.line_[index].AsFloatPoint();
        }
    }
    return GraphPointsToVerb(order - 1);
}

/**
 * @brief Access the weighted quadratic representation.
 * @param c First scalar operand.
 * @param reducePts Destination for the reduced control sequence.
 * @return Weighted quadratic controls.
 */
ContourPath::Verb ReduceOrder::Conic(const FloatConic& c, FloatPoint* reducePts) {
    ContourPath::Verb verb = ReduceOrder::Quad(c.pts_, reducePts);
    if (verb > ContourPath::LINE_VERB && c.w_ == 1) {
        return ContourPath::QUAD_VERB;
    }
    return verb == ContourPath::QUAD_VERB ? ContourPath::CONIC_VERB : verb;
}

/**
 * @brief Access the four-control polynomial representation.
 * @param a Source control sequence.
 * @param reducePts Destination for the reduced control sequence.
 * @return Four cubic controls in increasing parameter order.
 */
ContourPath::Verb ReduceOrder::Cubic(const FloatPoint a[4], FloatPoint* reducePts) {
    if (DoublePoint::ApproximatelyEqual(a[0], a[1]) &&
        DoublePoint::ApproximatelyEqual(a[0], a[2]) &&
        DoublePoint::ApproximatelyEqual(a[0], a[3])) {
        reducePts[0] = a[0];
        return ContourPath::MOVE_VERB;
    }
    DCubic cubic;
    cubic.Set(a);
    ReduceOrder reducer;
    int         order = reducer.Reduce(cubic, ALLOW_QUADRATICS);

    /*
     * cubic became line or quad
     */
    if (order == 2 || order == 3) {
        for (int index = 0; index < order; ++index) {
            *reducePts++ = reducer.quad_[index].AsFloatPoint();
        }
    }
    return GraphPointsToVerb(order - 1);
}

}
