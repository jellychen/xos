/**
 * @file fixed-cubic.h
 * @brief Fixed-grid subdivision for binary scan edges and dashed centerlines.
 */

#ifndef XOS_PICASSO_GEOMETRY_FIXED_CUBIC_H
#define XOS_PICASSO_GEOMETRY_FIXED_CUBIC_H

#include "fixed-point.h"
#include "../core/failure.h"

#include <stdexcept>

namespace XOS::Picasso::Detail {

/**
 * @brief Tests a control's distance to the closed chord in subpixel coordinates.
 * @param control Control point relative to the chord origin.
 * @param delta Chord displacement.
 * @param lengthSquared Chord length squared.
 * @param toleranceSquared Maximum squared control deviation in subpixel units.
 * @return Whether the control lies strictly within the flattening tolerance.
 */
inline bool
NearFixedChord(Point control, Point delta, double lengthSquared, double toleranceSquared) noexcept {
    const double dot = control.x_ * delta.x_ + control.y_ * delta.y_;
    if (dot >= lengthSquared) {
        control.x_ -= delta.x_;
        control.y_ -= delta.y_;
    } else if (dot > 0) {
        const double cross = control.x_ * delta.y_ - control.y_ * delta.x_;
        return cross * cross < toleranceSquared * lengthSquared;
    }
    return control.x_ * control.x_ + control.y_ * control.y_ < toleranceSquared;
}

/**
 * @brief Subdivides a cubic on a common subpixel grid and visits its accepted chords in order.
 * @param emit Visits the two fixed endpoints of each accepted chord.
 * @param a Start of the curve.
 * @param b First control.
 * @param c Second control.
 * @param d Endpoint.
 * @param toleranceSquared Maximum squared deviation in subpixel units.
 * @param depth Subdivision depth.
 * @throws std::length_error If subdivision exceeds the recursion bound.
 */
void FlattenFixedCubic(
    const auto& emit,
    FixedPoint  a,
    FixedPoint  b,
    FixedPoint  c,
    FixedPoint  d,
    double      toleranceSquared,
    unsigned    depth) {
    const Point  delta{double(d.x_ - a.x_), double(d.y_ - a.y_)};
    const double lengthSquared = delta.x_ * delta.x_ + delta.y_ * delta.y_;
    if (NearFixedChord(
            {double(b.x_ - a.x_), double(b.y_ - a.y_)}, delta, lengthSquared, toleranceSquared) &&
        NearFixedChord(
            {double(c.x_ - a.x_), double(c.y_ - a.y_)}, delta, lengthSquared, toleranceSquared)) {
        emit(a, d);
        return;
    }
    if (depth == 20) {
        Fail<std::length_error>("Picasso cubic exceeds subdivision limit");
    }
    const auto ab = a.Midpoint(b), bc = b.Midpoint(c), cd = c.Midpoint(d);
    const auto abc = ab.Midpoint(bc), bcd = bc.Midpoint(cd), middle = abc.Midpoint(bcd);
    FlattenFixedCubic(emit, a, ab, abc, middle, toleranceSquared, depth + 1);
    FlattenFixedCubic(emit, middle, bcd, cd, d, toleranceSquared, depth + 1);
}

}

#endif
