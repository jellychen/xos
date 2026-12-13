/**
 * @file cubic-to-quads.cc
 * @brief Bound the error of reducing a cubic fragment to quadratic pieces.
 */

/*
 * Copyright 2015 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "../curve/cubic.h"
#include "../curve/point.h"
#include "../curve/quad.h"
#include "../storage.h"

namespace XOS::Picasso::Detail::Boolean {

/*
 * http://stackoverflow.com/questions/2009160/how-do-i-convert-the-2-control-points-of-a-cubic-curve-to-the-single-control-poi
 */

/*
 * Let's call the control points of the cubic Q0..Q3 and the control points of the quadratic P0..P2.
 * Then for degree elevation, the equations are:
 *
 * Q0 = P0
 * Q1 = 1/3 P0 + 2/3 P1
 * Q2 = 2/3 P1 + 1/3 P2
 * Q3 = P2
 * In your case you have Q0..Q3 and you're solving for P0..P2. There are two ways to compute P1 from
 *  the equations above:
 *
 * P1 = 3/2 Q1 - 1/2 Q0
 * P1 = 3/2 Q2 - 1/2 Q3
 * If this is a degree-elevated cubic, then both equations will give the same answer for P1. Since
 *  it's likely not, your best bet is to average them. So,
 *
 * P1 = -1/4 Q0 + 3/4 Q1 + 3/4 Q2 - 1/4 Q3
 */

/*
 * used for testing only
 */

/**
 * @brief Enumerate corners clockwise from the top left in screen coordinates.
 * @return Rectangle corners in clockwise order.
 */
DQuad DCubic::ToQuad() const {
    DQuad quad;
    quad[0]                  = pts_[0];
    const DoublePoint fromC1 = {
        (3 * pts_[1].x_ - pts_[0].x_) / 2, (3 * pts_[1].y_ - pts_[0].y_) / 2};
    const DoublePoint fromC2 = {
        (3 * pts_[2].x_ - pts_[3].x_) / 2, (3 * pts_[2].y_ - pts_[3].y_) / 2};
    quad[1].x_ = (fromC1.x_ + fromC2.x_) / 2;
    quad[1].y_ = (fromC1.y_ + fromC2.y_) / 2;
    quad[2]    = pts_[3];
    return quad;
}

}
