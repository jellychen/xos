/**
 * @file groove.cc
 * @brief Constructs thread cutter sections with asymmetric and tapered flanks.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "groove.h"

#include "flank.h"
#include "solid/curve/drawing-angle.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::TS::Solid::Threads {

namespace Detail {
/**
 * @brief Evaluates the tangent on the standard reduced flank interval.
 * @param radians Angle in radians.
 * @return Signed tangent.
 */
double FlankTangent(double radians) noexcept {
    return Solid::Detail::DrawingTangent(radians);
}
}

namespace {
/**
 * @brief Evaluates both flank slopes in the stored orientation.
 * @param g Cutting groove.
 * @return Tangent of each flank.
 */
glm::dvec2 Slopes(const Groove& g) noexcept {
    return {Detail::FlankTangent(g.flanks_.x), Detail::FlankTangent(g.flanks_.y)};
}

/**
 * @brief Computes the cutter overrun using precomputed slopes.
 * @param g Thread geometry.
 * @param widen Sum of flank slopes.
 * @return Radial overrun.
 */
double Overrun(const Groove& g, double widen) noexcept {
    const auto limit = (g.internal_ ? .1 : .05) * g.pitch_;
    return widen > 0. ? std::min(limit, g.flat_ / (2. * widen)) : limit;
}

/**
 * @brief Measures the slot between two straight flanks.
 * @param g Thread geometry.
 * @param radius Radius of the section.
 * @param widen Sum of flank slopes.
 * @return Signed axial distance.
 */
double Opening(const Groove& g, double radius, double widen) noexcept {
    const auto into = g.internal_ ? radius - g.crest_ : g.crest_ - radius;
    return g.pitch_ - g.flat_ - into * widen;
}
}

/**
 * @brief Evaluates the axial cut width at a radius.
 * @param radius Distance from the axis in millimetres.
 * @return Signed width in millimetres.
 */
double Groove::Width(double radius) const noexcept {
    const auto t = Slopes(*this);
    return Opening(*this, radius, t.x + t.y);
}

/**
 * @brief Resolves the two flank offsets independently.
 * @param radius Radial location in millimetres.
 * @return Lower and upper distances from the root centre.
 */
glm::dvec2 Groove::Extents(double radius) const noexcept {
    const auto t = Slopes(*this);
    return .5 * Opening(*this, root_, t.x + t.y) + std::abs(radius - root_) * t;
}

/**
 * @brief Reads the basic outer radius.
 * @return Radius in millimetres.
 */
double Groove::MajorRadius() const noexcept {
    return internal_ ? root_ : crest_;
}

/**
 * @brief Translates the entire groove radially without changing its depth.
 * @param diameter New major diameter in millimetres.
 * @return Shifted copy.
 */
Groove Groove::AtMajor(double diameter) const noexcept {
    auto       g     = *this;
    const auto shift = diameter * .5 - MajorRadius();
    g.crest_ += shift;
    g.root_ += shift;
    return g;
}

/**
 * @brief Moves the gauged diameter to the start of a tapered thread.
 * @return Starting diameter in millimetres.
 */
double Groove::StartMajor() const noexcept {
    return 2. * MajorRadius() - (internal_ ? 0. : taper_.value_or(0.) * gauge_.value_or(0.));
}

/**
 * @brief Limits cutter overrun to leave material at the crest.
 * @return Radial overrun in millimetres.
 */
double Groove::Reach() const noexcept {
    const auto t = Slopes(*this);
    return Overrun(*this, t.x + t.y);
}

/**
 * @brief Builds the straight or tapered axial cutter polygon.
 * @param faceRadius Radius of the cylindrical stock in millimetres, unused for tapers.
 * @return Four counterclockwise radius and axial coordinate pairs and their cutting width.
 */
CutSection Groove::Section(double faceRadius) const noexcept {
    const auto t     = Slopes(*this);
    const auto widen = t.x + t.y, h = .5 * Opening(*this, root_, widen),
               reach = Overrun(*this, widen);
    CutSection out;
    auto& [p, width] = out;
    if (taper_) {
        const double sign = internal_ ? -1. : 1.;
        const auto   q = sign * *taper_ * .5, d = sign * (crest_ - root_) + reach;
        const auto   lo = -(h + d * t.x) / (1. + q * t.x), hi = (h + d * t.y) / (1. - q * t.y);
        const auto   edge    = [&](double z) { return glm::dvec2(root_ + sign * (d + q * z), z); };
        p[internal_ ? 0 : 1] = edge(lo);
        p[internal_ ? 3 : 2] = edge(hi);
        p[internal_ ? 1 : 0] = {root_, -h};
        p[internal_ ? 2 : 3] = {root_, h};
        width                = hi - lo;
    } else {
        const auto inner = std::min(faceRadius, crest_);
        const auto low   = internal_ ? std::max(inner - reach, .5 * inner) : root_;
        const auto high  = internal_ ? root_ : std::max(faceRadius, crest_) + reach;
        const auto left = h + std::abs(low - root_) * t, right = h + std::abs(high - root_) * t;
        p[0]  = {low, -left.x};
        p[1]  = {high, -right.x};
        p[2]  = {high, right.y};
        p[3]  = {low, left.y};
        width = Opening(*this, internal_ ? low : high, widen);
    }
    return out;
}

}
