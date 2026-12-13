/**
 * @file convexity.cc
 * @brief Recognize convex contours by tangent turns and coordinate reversals.
 */

/*
 * Copyright 2025 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "storage.h"

#include <cassert>

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Indicates the orientation of the first nondegenerate turn.
 */
enum class ContourPathFirstDirection {
    /**
     * @brief Unknown for contour path first direction.
     */
    UNKNOWN,

    /**
     * @brief Clockwise traversal.
     */
    CW,

    /**
     * @brief Counterclockwise traversal.
     */
    CCW
};

/**
 * @brief Classify the sign of the selected component.
 * @param x Horizontal coordinate or scalar component.
 * @return Minus one, zero or one according to orientation.
 */
static int Sign(Scalar x) {
    return x < 0;
}

constexpr int kValueNeverReturnedBySign = 2;

/**
 * @brief Classifies consecutive tangent directions during convexity testing.
 */
enum DirChange {
    /**
     * @brief Unknown dir change for dir change.
     */
    UNKNOWN_DIR_CHANGE,

    /**
     * @brief Left dir change for dir change.
     */
    LEFT_DIR_CHANGE,

    /**
     * @brief Right dir change for dir change.
     */
    RIGHT_DIR_CHANGE,

    /**
     * @brief Straight dir change for dir change.
     */
    STRAIGHT_DIR_CHANGE,

    /*
     * if double back, allow simple lines to be convex
     */

    /**
     * @brief Backwards dir change for dir change.
     */
    BACKWARDS_DIR_CHANGE,

    /**
     * @brief Invalid dir change for dir change.
     */
    INVALID_DIR_CHANGE
};

/*
 * only valid for a single contour
 */

/**
 * @brief Accumulates turns and axis reversals to detect a change of orientation.
 */
struct Convexicator {
    /*
     * The direction returned is only valid if the path is determined convex
     */

    /**
     * @brief Read the orientation of the first contour.
     * @return Orientation of the first nondegenerate turn.
     */
    ContourPathFirstDirection GetFirstDirection() const {
        return first_direction_;
    }

    /**
     * @brief Record the move point.
     * @param pt Candidate position in path coordinates.
     */
    void SetMovePt(const FloatPoint& pt) {
        first_pt_ = last_pt_ = pt;
        expected_dir_        = INVALID_DIR_CHANGE;
    }

    /**
     * @brief Register the position in path coordinates.
     * @param pt Candidate position in path coordinates.
     * @return True when the point is compatible with the turn sequence.
     */
    bool AddPt(const FloatPoint& pt) {
        if (last_pt_ == pt) {
            return true;
        }

        /*
         * should only be true for first non-zero vector after setMovePt was called. It is possible
         * we doubled backed at the start so need to check if last_vec_ is zero or not.
         */
        if (first_pt_ == last_pt_ && expected_dir_ == INVALID_DIR_CHANGE &&
            last_vec_ == FloatPoint{}) {
            last_vec_  = pt - last_pt_;
            first_vec_ = last_vec_;
        } else if (!this->AddVec(pt - last_pt_)) {
            return false;
        }
        last_pt_ = pt;
        return true;
    }

    /**
     * @brief Test whether the geometry is concave by sign.
     * @param points Control sequence in path order.
     * @param count Number of active elements.
     * @return True when the geometry is concave by sign.
     */
    static bool IsConcaveBySign(const FloatPoint points[], int count) {
        if (count <= 3) {
            /*
             * point, line, or triangle are always convex
             */
            return false;
        }

        const FloatPoint* last    = points + count;
        FloatPoint        currPt  = *points++;
        FloatPoint        firstPt = currPt;
        int               dxes    = 0;
        int               dyes    = 0;
        int               lastSx  = kValueNeverReturnedBySign;
        int               lastSy  = kValueNeverReturnedBySign;
        for (int outerLoop = 0; outerLoop < 2; ++outerLoop) {
            while (points != last) {
                FloatVector vec = *points - currPt;
                if (vec != FloatPoint{}) {
                    /*
                     * give up if vector construction failed
                     */
                    if (!vec.IsFinite()) {
                        /*
                         * treat as concave
                         */
                        return true;
                    }
                    int sx = Sign(vec.x_);
                    int sy = Sign(vec.y_);
                    dxes += (sx != lastSx);
                    dyes += (sy != lastSy);
                    if (dxes > 3 || dyes > 3) {
                        return true;
                    }
                    lastSx = sx;
                    lastSy = sy;
                }
                currPt = *points++;
                if (outerLoop) {
                    break;
                }
            }
            points = &firstPt;
        }

        /*
         * that is, it may be convex, don't know yet
         */
        return false;
    }

    /**
     * @brief Close the current contour at its starting point.
     * @return True when the contour could be closed.
     */
    bool Close() {
        /*
         * If this was an explicit close, there was already a lineTo to fFirstPoint, so this
         * AddPt() is a no-op. Otherwise, the addPt implicitly closes the contour. In either case,
         * we have to check the direction change along the first vector in case it is concave.
         */
        return this->AddPt(first_pt_) && this->AddVec(first_vec_);
    }

    /**
     * @brief Reject infinite coordinates and unordered floating-point values.
     * @return True when all tested values are finite.
     */
    bool IsFinite() const {
        return is_finite_;
    }

    /**
     * @brief Read the number of coordinate direction changes.
     * @return Number of coordinate direction changes.
     */
    int Reversals() const {
        return reversals_;
    }

private:

    /**
     * @brief Classify the turn between successive nonzero directions.
     * @param curVec Current edge direction.
     * @return Classification of the turn.
     */
    DirChange DirectionChange(const FloatVector& curVec) {
        Scalar cross = FloatPoint::CrossProduct(last_vec_, curVec);
        if (!Boolean::IsFinite(cross)) {
            return UNKNOWN_DIR_CHANGE;
        }
        if (cross == 0) {
            return last_vec_.Dot(curVec) < 0 ? BACKWARDS_DIR_CHANGE : STRAIGHT_DIR_CHANGE;
        }
        return cross > 0 ? RIGHT_DIR_CHANGE : LEFT_DIR_CHANGE;
    }

    /**
     * @brief Include the next displacement in the convexity calculation.
     * @param curVec Current edge direction.
     * @return True when the turn remains compatible with convexity.
     */
    bool AddVec(const FloatVector& curVec) {
        DirChange dir = this->DirectionChange(curVec);
        switch (dir) {
        /*
         * fall through
         */
        case LEFT_DIR_CHANGE:
        case RIGHT_DIR_CHANGE:
            if (INVALID_DIR_CHANGE == expected_dir_) {
                expected_dir_    = dir;
                first_direction_ = (RIGHT_DIR_CHANGE == dir) ? ContourPathFirstDirection::CW
                                                             : ContourPathFirstDirection::CCW;
            } else if (dir != expected_dir_) {
                first_direction_ = ContourPathFirstDirection::UNKNOWN;
                return false;
            }
            last_vec_ = curVec;
            break;
        case STRAIGHT_DIR_CHANGE: break;
        case BACKWARDS_DIR_CHANGE:

            /*
             * allow path to reverse direction twice
             * Given path.MoveTo(0, 0); path.LineTo(1, 1);
             * - 1st reversal: direction change formed by line (0,0 1,1), line (1,1 0,0)
             * - 2nd reversal: direction change formed by line (1,1 0,0), line (0,0 1,1)
             */
            last_vec_ = curVec;
            return ++reversals_ < 3;
        case UNKNOWN_DIR_CHANGE: return (is_finite_ = false);
        case INVALID_DIR_CHANGE: return false; break;
        }
        return true;
    }

    /*
     * The first point of the contour, e.g. MoveTo(x,y)
     */

    /**
     * @brief Initial endpoint used to close the current contour.
     */
    FloatPoint first_pt_{0, 0};

    /*
     * The direction leaving first_pt_ to the next vertex
     */

    /**
     * @brief Initial direction used to test the closing turn.
     */
    FloatVector first_vec_{0, 0};

    /*
     * The last point passed to AddPt()
     */

    /**
     * @brief Most recently accepted endpoint in path coordinates.
     */
    FloatPoint last_pt_{0, 0};

    /*
     * The direction that brought the path to last_pt_
     */

    /**
     * @brief Previous nonzero direction used for the turn test.
     */
    FloatVector last_vec_{0, 0};

    /**
     * @brief Turn direction established by the first noncollinear edges.
     */
    DirChange expected_dir_{INVALID_DIR_CHANGE};

    /**
     * @brief Orientation of the first nondegenerate contour.
     */
    ContourPathFirstDirection first_direction_{ContourPathFirstDirection::UNKNOWN};

    /**
     * @brief Number of coordinate direction changes seen so far.
     */
    int reversals_{0};

    /**
     * @brief Whether the accumulated coordinates remain representable.
     */
    bool is_finite_{true};
};

/**
 * @brief Discard moves that introduce no drawable geometry.
 * @param pts Control points in path order.
 * @param vbs Source command sequence.
 */
static void TrimTrailingMoves(Span<const FloatPoint>& pts, Span<const ContourPathVerb>& vbs) {
    size_t vbCount = vbs.size();
    while (vbCount > 0 && vbs[vbCount - 1] == ContourPathVerb::MOVE) {
        vbCount -= 1;
    }
    if (size_t delta = vbs.size() - vbCount) {
        assert(pts.size() >= delta);
        pts = {pts.data(), pts.size() - delta};
        vbs = {vbs.data(), vbs.size() - delta};
    }
}

/**
 * @brief Check whether the contour has a consistent turn direction.
 * @return True when the contour has a consistent turn direction.
 */
bool ContourPath::IsConvex() const {
    auto                             points = this->Points();
    std::span<const ContourPathVerb> vbs    = verbs_;

    TrimTrailingMoves(points, vbs);

    if (vbs.empty()) {
        return true;
    }

    /*
     * Check to see if path changes direction more than three times as quick concave test
     */
    if (Convexicator::IsConcaveBySign(points.data(), points.size())) {
        return false;
    }

    int          contourCount = 0;
    bool         needsClose   = false;
    Convexicator state;

    auto iter = ContourReader(*this);
    while (auto rec = iter.Next()) {
        auto verb = rec->verb_;
        auto pts  = rec->points_;

        /*
         * Looking for the last moveTo before non-move verbs start
         */
        if (contourCount == 0) {
            if (verb == ContourPathVerb::MOVE) {
                state.SetMovePt(pts[0]);
            } else {
                /*
                 * Starting the actual contour, fall through to c=1 to add the points
                 */
                contourCount++;
                needsClose = true;
            }
        }

        /*
         * Accumulating points into the Convexicator until we hit a close or another move
         */
        if (contourCount == 1) {
            if (verb == ContourPathVerb::CLOSE || verb == ContourPathVerb::MOVE) {
                if (!state.Close()) {
                    return false;
                }
                needsClose = false;
                contourCount++;
            } else {
                /*
                 * lines add 1 point, cubics add 3, conics and quads add 2
                 */
                int count = int(pts.size()) - 1;
                assert(count > 0);
                for (int i = 1; i <= count; ++i) {
                    if (!state.AddPt(pts[i])) {
                        return false;
                    }
                }
            }
        } else {
            /*
             * The first contour has closed and anything other than spurious trailing moves means
             * there's multiple contours and the path can't be convex
             */
            if (verb != ContourPathVerb::MOVE) {
                return false;
            }
        }
    }

    /*
     * If the path isn't explicitly closed do so implicitly
     */
    if (needsClose && !state.Close()) {
        return false;
    }

    const auto firstDir = state.GetFirstDirection();
    if (firstDir == ContourPathFirstDirection::UNKNOWN && state.Reversals() >= 3) {
        return false;
    }

    return true;
}
}
