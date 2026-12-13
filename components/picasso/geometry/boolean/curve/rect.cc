/**
 * @file rect.cc
 * @brief Axis-aligned enclosures of double-precision control polygons.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "rect.h"
#include "../intersection/parameter-curve.h"
#include "../storage.h"
#include "conic.h"
#include "cubic.h"
#include "quad.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Compute an enclosure from the supplied geometry.
 * @param curve Curve participating in the current calculation.
 * @param sub Restricted portion of the curve.
 * @param startT Initial parameter along the source curve.
 * @param endT Terminal parameter along the source curve.
 */
void DoubleRect::SetBounds(const DQuad& curve, const DQuad& sub, double startT, double endT) {
    Set(sub[0]);
    Add(sub[2]);
    double tValues[2];
    int    roots = 0;
    if (!sub.MonotonicInX()) {
        roots = DQuad::FindExtrema(&sub[0].x_, tValues);
    }
    if (!sub.MonotonicInY()) {
        roots += DQuad::FindExtrema(&sub[0].y_, &tValues[roots]);
    }
    for (int index = 0; index < roots; ++index) {
        double t = startT + (endT - startT) * tValues[index];
        Add(curve.PtAtT(t));
    }
}

/**
 * @brief Compute an enclosure from the supplied geometry.
 * @param curve Curve participating in the current calculation.
 * @param sub Restricted portion of the curve.
 * @param startT Initial parameter along the source curve.
 * @param endT Terminal parameter along the source curve.
 */
void DoubleRect::SetBounds(const DConic& curve, const DConic& sub, double startT, double endT) {
    Set(sub[0]);
    Add(sub[2]);
    double tValues[2];
    int    roots = 0;
    if (!sub.MonotonicInX()) {
        roots = DConic::FindExtrema(&sub[0].x_, sub.weight_, tValues);
    }
    if (!sub.MonotonicInY()) {
        roots += DConic::FindExtrema(&sub[0].y_, sub.weight_, &tValues[roots]);
    }
    for (int index = 0; index < roots; ++index) {
        double t = startT + (endT - startT) * tValues[index];
        Add(curve.PtAtT(t));
    }
}

/**
 * @brief Compute an enclosure from the supplied geometry.
 * @param curve Curve participating in the current calculation.
 * @param sub Restricted portion of the curve.
 * @param startT Initial parameter along the source curve.
 * @param endT Terminal parameter along the source curve.
 */
void DoubleRect::SetBounds(const DCubic& curve, const DCubic& sub, double startT, double endT) {
    Set(sub[0]);
    Add(sub[3]);
    double tValues[4];
    int    roots = 0;
    if (!sub.MonotonicInX()) {
        roots = DCubic::FindExtrema(&sub[0].x_, tValues);
    }
    if (!sub.MonotonicInY()) {
        roots += DCubic::FindExtrema(&sub[0].y_, &tValues[roots]);
    }
    for (int index = 0; index < roots; ++index) {
        double t = startT + (endT - startT) * tValues[index];
        Add(curve.PtAtT(t));
    }
}

/**
 * @brief Compute an enclosure from the supplied geometry.
 * @param curve Curve participating in the current calculation.
 */
void DoubleRect::SetBounds(const TCurve& curve) {
    curve.SetBounds(this);
}

}
