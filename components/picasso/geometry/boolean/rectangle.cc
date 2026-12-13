/**
 * @file rectangle.cc
 * @brief Detect axis-aligned rectangular contours with redundant collinear edges.
 */

/*
 * Copyright 2025 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "storage.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Encode the direction of an axis-aligned edge.
 * @param dx Horizontal displacement in path units.
 * @param dy Vertical displacement in path units.
 * @return Encoded axis and orientation.
 */
static int RectMakeDir(Scalar dx, Scalar dy) {
    return ((0 != dx) << 0) | ((dx > 0 || dy > 0) << 1);
}

/*
 * Non-partial rectangle recognition from ContourPathPriv::IsRectContour.
 */

/**
 * @brief Recognize a closed axis-aligned rectangle allowing redundant collinear edges.
 * @param bounds Axis-aligned limits in path coordinates.
 * @return True when the input represents a rectangle.
 */
bool ContourPath::IsRect(FloatRect* bounds) const {
    auto                             ptSpan = Points();
    std::span<const ContourPathVerb> vbSpan = verbs_;
    if (ptSpan.size() < 4 || vbSpan.size() < 4) {
        return false;
    }
    size_t       currVerb = 0;
    const size_t verbCnt  = vbSpan.size();

    int corners = 0;

    /*
     * used to determine if final line falls on a diagonal
     */
    FloatPoint closeXY;

    /*
     * used to construct line from previous point
     */
    FloatPoint lineStart;

    /*
     * first point in the rect (last of first moves)
     */
    const FloatPoint* firstPt = nullptr;

    /*
     * last point in the rect (last of lines or first if closed)
     */
    const FloatPoint* lastPt = nullptr;
    FloatPoint        firstCorner;
    FloatPoint        thirdCorner;
    const FloatPoint* pts = ptSpan.data();
    lineStart.Set(0, 0);

    /*
     * -1 to 3; -1 is uninitialized
     */
    signed char directions[]  = {-1, -1, -1, -1, -1};
    bool        closedOrMoved = false;
    bool        autoClose     = false;
    while (currVerb < verbCnt) {
        ContourPathVerb verb = vbSpan[currVerb];
        switch (verb) {
        case ContourPathVerb::CLOSE: autoClose = true; [[fallthrough]];
        case ContourPathVerb::LINE:  {
            if (ContourPathVerb::CLOSE != verb) {
                lastPt = pts;
            }
            FloatPoint  lineEnd   = ContourPathVerb::CLOSE == verb ? *firstPt : *pts++;
            FloatVector lineDelta = lineEnd - lineStart;
            if (lineDelta.x_ && lineDelta.y_) {
                /*
                 * diagonal
                 */
                return false;
            }
            if (!lineDelta.IsFinite()) {
                /*
                 * path contains infinity or NaN
                 */
                return false;
            }
            if (lineStart == lineEnd) {
                /*
                 * single point on side OK
                 */
                break;
            }

            /*
             * 0 to 3
             */
            int nextDirection = RectMakeDir(lineDelta.x_, lineDelta.y_);
            if (0 == corners) {
                directions[0] = nextDirection;
                corners       = 1;
                closedOrMoved = false;
                lineStart     = lineEnd;
                break;
            }
            if (closedOrMoved) {
                /*
                 * closed followed by a line
                 */
                return false;
            }
            if (autoClose && nextDirection == directions[0]) {
                /*
                 * colinear with first
                 */
                break;
            }
            closedOrMoved = autoClose;
            if (directions[corners - 1] == nextDirection) {
                if (3 == corners && ContourPathVerb::LINE == verb) {
                    thirdCorner = lineEnd;
                }
                lineStart = lineEnd;

                /*
                 * colinear segment
                 */
                break;
            }
            directions[corners++] = nextDirection;

            /*
             * opposite lines must point in opposite directions; xoring them should equal 2
             */
            switch (corners) {
            case 2: firstCorner = lineStart; break;
            case 3:
                if ((directions[0] ^ directions[2]) != 2) {
                    return false;
                }
                thirdCorner = lineEnd;
                break;
            case 4:
                if ((directions[1] ^ directions[3]) != 2) {
                    return false;
                }
                break;
            default:

                /*
                 * too many direction changes
                 */
                return false;
            }
            lineStart = lineEnd;
            break;
        }
        case ContourPathVerb::QUAD:
        case ContourPathVerb::CONIC:
        case ContourPathVerb::CUBIC:

            /*
             * quadratic, cubic not allowed
             */
            return false;
        case ContourPathVerb::MOVE:
            if (!corners) {
                firstPt = pts;
            } else {
                closeXY = *firstPt - *lastPt;
                if (closeXY.x_ && closeXY.y_) {
                    /*
                     * we're diagonal, abort
                     */
                    return false;
                }
            }
            lineStart     = *pts++;
            closedOrMoved = true;
            break;
        default: return false;
        }
        currVerb++;
    }
    if (corners < 3 || corners > 4 || !lastPt || !firstPt) {
        return false;
    }
    closeXY = *firstPt - *lastPt;
    if (closeXY.x_ && closeXY.y_) {
        return false;
    }
    *bounds = {
        std::min(firstCorner.x_, thirdCorner.x_),
        std::min(firstCorner.y_, thirdCorner.y_),
        std::max(firstCorner.x_, thirdCorner.x_),
        std::max(firstCorner.y_, thirdCorner.y_)};
    return true;
}
}
