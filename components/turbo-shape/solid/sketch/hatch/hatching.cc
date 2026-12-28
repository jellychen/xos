/**
 * @file hatching.cc
 * @brief Generates complete planar hatch patterns within one common work allowance.
 * @details C++20 adaptation of SolidCore planar hatching. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "hatching.h"

#include "cycle.h"
#include "domain.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <new>
#include <numbers>

namespace XOS::TS::Solid {

namespace {
/**
 * @brief Validates one line family before allocating any profile or output data.
 * @param family Signed offsets and sequence.
 * @throws Refusal On a nonfinite or out-of-range value.
 */
void ValidateFamily(const HatchFamily& family) {
    using namespace Detail::Hatch;
    const auto length = [](double v) { return std::abs(v) <= 1.e5; };
    Require(family.dashes_.size() <= Hatching::kMaxDashes, "more than 6 dash entries");
    Require(std::abs(family.angle_) <= 1.e6, "angle must be finite and within +/-1000000 radians");
    Require(InRange(family.origin_), "origin must be finite and within +/-100000 mm");
    Require(
        length(family.delta_x_) && length(family.delta_y_),
        "deltas must be finite and within +/-100000 mm");
    Require(family.delta_y_ != 0., "perpendicular spacing must be nonzero");
    double period = 0.;
    for (const double dash : family.dashes_) {
        Require(length(dash), "dash lengths must be finite and within +/-100000 mm");
        period += std::abs(dash);
    }
    Require(
        family.dashes_.empty() || period > 0.,
        "a nonempty dash sequence must have a positive finite period");
}

/**
 * @brief Enumerates one family in ascending signed member order.
 * @param family Validated pattern.
 * @param domain Prepared profile with reusable buffers.
 * @param budget Shared allowance.
 * @param marks Private output in drawing order.
 * @throws Refusal On a failed enclosure or exhausted budget.
 */
void Generate(
    const HatchFamily&      family,
    Detail::Hatch::Domain&  domain,
    Detail::Hatch::Budget&  budget,
    std::vector<HatchMark>& marks) {
    using namespace Detail::Hatch;
    budget.Work();
    const Frame frame(family);
    const auto [low, high] = domain.Prepare(frame, budget);
    const double a = low / family.delta_y_, b = high / family.delta_y_;
    Require(std::isfinite(a) && std::isfinite(b), "nonfinite hatch arithmetic");
    const auto first = std::floor(std::min(a, b)) - 1., last = std::ceil(std::max(a, b)) + 1.;
    Require(
        first >= -0x1p52 && last <= 0x1p52 && first <= last,
        "hatch line or cycle index is not safely representable");
    budget.Lines(static_cast<std::uint64_t>(last - first) + 1);
    const Cycle           cycle(family.dashes_, budget);
    const auto            spacing = Phase::Read(family.delta_y_, budget);
    std::optional<double> previous;
    for (auto i = static_cast<std::int64_t>(first); i <= static_cast<std::int64_t>(last); ++i) {
        budget.Work();
        const auto [bound, offset] = spacing.Times(i, budget).Round(budget);
        Require(
            !previous || (family.delta_y_ > 0. ? offset > *previous : offset < *previous),
            "line spacing loses numeric progress");
        previous           = offset;
        const auto windows = domain.Clip(frame, bound, budget);
        if (!windows.empty()) {
            const auto phase = family.dashes_.empty()
                                   ? Phase{}
                                   : Phase::Read(family.delta_x_, budget).Times(i, budget);
            cycle.Draw(frame, offset, phase, windows, budget, marks);
        }
    }
}
}

/**
 * @brief Clips a pattern to polygon loops or a canonical disk or annulus.
 * @details Polygon sides must meet exactly. Holes are strictly internal and disjoint.
 * @param families Families in drawing order, borrowing their dash storage for the call.
 * @param region Borrowed outer loop and holes in the same millimetre frame.
 * @param error Optional destination for a static diagnostic, cleared on success.
 * @return Complete ordered marks, possibly empty, or no value on refusal or exhaustion.
 */
std::optional<std::vector<HatchMark>> Hatching::ClipLineFamily(
    std::span<const HatchFamily> families,
    const ProfileRegion&         region,
    std::string_view*            error) {
    using namespace Detail::Hatch;
    if (error) {
        *error = {};
    }
    try {
        Require(families.size() <= kMaxFamilies, "more than 64 line families");
        for (const auto& family : families) {
            ValidateFamily(family);
        }
        Budget                 budget;
        Domain                 domain(region, budget);
        std::vector<HatchMark> marks;
        for (const auto& family : families) {
            Generate(family, domain, budget, marks);
        }
        return marks;
    } catch (const Refusal& failure) {
        if (error) {
            *error = failure.reason_;
        }
    } catch (const std::bad_alloc&) {
        if (error) {
            *error = "clipping allocation failed";
        }
    }
    return {};
}

/**
 * @brief Creates the outer loop of a filled pen disk as two positive semicircles.
 * @param at Pen centre in millimetres.
 * @param width Full pen diameter in millimetres.
 * @return Owned loop for ProfileRegion, absent if the radius cannot move both coordinates.
 */
std::optional<std::array<SketchSegment, 2>> Hatching::DotRegion(
    glm::dvec2 at,
    double     width) noexcept {
    const double radius = width * .5;
    if (!(std::isfinite(radius) && radius > 0.)) {
        return {};
    }
    for (const double x : {at.x, at.y}) {
        if (!std::isfinite(x) || x + radius <= x || x - radius >= x) {
            return {};
        }
    }
    constexpr double pi = std::numbers::pi;
    return std::array<SketchSegment, 2>{
        CircularArc{at, radius, 0., pi},
        CircularArc{at, radius, pi, pi}
    };
}

}
