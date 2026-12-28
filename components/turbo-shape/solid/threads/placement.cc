/**
 * @file placement.cc
 * @brief Places basic and tolerance-adjusted thread cutters.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "specification.h"

#include "flank.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid::Threads {

namespace {
/**
 * @brief Validates radial ordering and remaining flat widths.
 * @param g Provisional groove.
 * @param rootFlat Width at its deepest point.
 * @return True for a finite groove with positive depth.
 */
bool Valid(const Groove& g, double rootFlat) noexcept {
    const std::array values{
        g.flanks_.x, g.flanks_.y, g.crest_, g.flat_, g.root_, g.depth_, g.pitch_, rootFlat};
    return std::ranges::all_of(values, [](double x) { return std::isfinite(x); }) &&
           g.crest_ > 0. && g.root_ > 0. && g.depth_ > 0. && g.flat_ > 0. && g.pitch_ > 0. &&
           rootFlat >= 0. && (g.internal_ ? g.root_ > g.crest_ : g.root_ < g.crest_);
}

/**
 * @brief Places a diameter in an open, half-open or closed tolerance interval.
 * @param bounds Diameter bounds in millimetres.
 * @param value Translated basic diameter.
 * @return Midpoint or a one-sided clamp.
 */
double Place(const Bounds& bounds, double value) noexcept {
    const auto& [lo, hi] = bounds;
    if (lo && hi) {
        return (*lo + *hi) * .5;
    }
    if (lo) {
        return std::max(*lo, value);
    }
    return hi ? std::min(*hi, value) : value;
}
}

/**
 * @brief Returns the basic radial interval before cutter overrun.
 * @param thread Resolved diameter data.
 * @param side Side of the mating pair.
 * @return Inner and outer radii in millimetres.
 */
glm::dvec2 Span(const Specification& thread, Side side) noexcept {
    return side == Side::INTERNAL ? thread.hole_ : thread.shaft_;
}

/**
 * @brief Computes an axial cutting groove at basic size.
 * @param thread Resolved dimensions.
 * @param side Material side.
 * @return Checked cutter or no value for a round or invalid groove.
 */
std::optional<Groove> BasicGroove(const Specification& thread, Side side) noexcept {
    if (thread.item_ == Item::KNUCKLE) {
        return {};
    }
    const auto& angles   = thread.angles_;
    const bool  inside   = side == Side::INTERNAL;
    const auto  p        = inside ? thread.internal_ : thread.external_;
    const auto  slope    = Detail::FlankTangent(angles.x) + Detail::FlankTangent(angles.y);
    const auto  flat     = thread.pitch_ * .5 - std::abs(p.x - p.y) * .5 * slope;
    const auto  rootFlat = thread.pitch_ - flat - std::abs(p.x - p.z) * .5 * slope;
    Groove      g{
        inside ? glm::dvec2(angles.y, angles.x) : angles,
        p.x * .5,
        flat,
        p.z * .5,
        .5 * (thread.external_.x - thread.internal_.x),
        inside,
        thread.taper_,
        thread.gauge_,
        thread.length_,
        thread.pitch_};
    if (!Valid(g, rootFlat)) {
        return {};
    }
    return g;
}

/**
 * @brief Places the cutter at the middle of supplied class limits.
 * @param thread Resolved thread.
 * @param side Side to cut.
 * @param limits Matching class limits in millimetres, null for basic size.
 * @return Checked cutter or no value for an impossible or mismatched class.
 */
std::optional<Groove>
ModelledGroove(const Specification& thread, Side side, const Limits* limits) noexcept {
    auto basic = BasicGroove(thread, side);
    if (!basic || !limits) {
        return basic;
    }
    if (limits->side_ != side || thread.taper_) {
        return {};
    }
    for (const auto& b : {limits->major_, limits->minor_, limits->pitch_}) {
        if (b[0] && b[1] && *b[0] > *b[1]) {
            return {};
        }
        for (const auto x : b) {
            if (x && !(*x > 0. && std::isfinite(*x))) {
                return {};
            }
        }
    }

    auto&      g      = *basic;
    const bool inside = g.internal_;
    const auto p      = inside ? thread.internal_ : thread.external_;
    const auto pitch = Place(limits->pitch_, p.y), shift = pitch - p.y;
    const auto crest = Place(inside ? limits->minor_ : limits->major_, p.x + shift);
    const auto root  = Place(inside ? limits->major_ : limits->minor_, p.z + shift);
    const auto into  = [&](double a, double b) { return inside ? b - a : a - b; };
    const auto slope = Detail::FlankTangent(g.flanks_.x) + Detail::FlankTangent(g.flanks_.y);
    const auto tooth = g.flat_ + into(g.crest_, p.y * .5) * slope;
    g.crest_         = crest * .5;
    g.root_          = root * .5;
    g.flat_          = tooth - into(g.crest_, pitch * .5) * slope;
    g.depth_ = inside ? (thread.external_.x - crest) * .5 : (crest - thread.internal_.x) * .5;
    if (!Valid(g, thread.pitch_ - g.flat_ - into(g.crest_, g.root_) * slope)) {
        return {};
    }
    return basic;
}

/**
 * @brief Computes the face diameter required by the modelled thread.
 * @param thread Resolved thread.
 * @param side Side to cut.
 * @param limits Matching class limits, null for basic size.
 * @return Diameter in millimetres or no value on refusal.
 */
std::optional<double>
ModelledCrestDiameter(const Specification& thread, Side side, const Limits* limits) noexcept {
    const auto g = ModelledGroove(thread, side, limits);
    if (!g) {
        return {};
    }
    return 2. * g->crest_;
}

}
