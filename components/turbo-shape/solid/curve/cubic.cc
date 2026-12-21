/**
 * @file cubic.cc
 * @brief Tracks speed candidates over Bezier leaves and splits invalid profile spans.
 * @details C++20 adaptation of SolidCore and NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "cubic.h"
#include "curve-partition.h"
#include "property.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/common.hpp>

namespace XOS::TS::Solid {

namespace {
using Point    = glm::dvec3;
using Standing = CubicStanding;

/**
 * @brief Default model zone and numerical zero.
 */
constexpr double kZone = 1.e-5, kZero = 1.e-12;

/**
 * @brief Validates every coordinate before bounding box arithmetic.
 * @param cubic Input polygon.
 * @return Whether all coordinates lie inside the profile builder's limits.
 */
bool InRange(const SpatialCubic& cubic) noexcept {
    for (const auto& point : cubic) {
        if (!(std::abs(point.x) <= 1.e9 && std::abs(point.y) <= 1.e9 &&
              std::abs(point.z) <= 1.e9)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Splits at half parameter with one shared junction.
 * @param cubic Input polygon.
 * @return First and second exact restrictions in traversal order.
 */
std::pair<SpatialCubic, SpatialCubic> Halve(const SpatialCubic& cubic) noexcept {
    const auto& [a, b, c, d] = cubic;
    const auto ab = .5 * (a + b), bc = .5 * (b + c), cd = .5 * (c + d);
    const auto left = .5 * (ab + bc), right = .5 * (bc + cd), join = .5 * (left + right);
    return {
        {   a,    ab, left, join},
        {join, right,   cd,    d}
    };
}

/**
 * @brief Measures the hull of the two half polygons used by the spline bounding box.
 * @param cubic Input polygon.
 * @return Length of the axis-aligned box diagonal.
 */
double BoxSize(const SpatialCubic& cubic) noexcept {
    const auto [first, second] = Halve(cubic);
    auto low = first[0], high = low;
    for (unsigned i = 0; i < 3; ++i) {
        low  = glm::min(low, glm::min(first[i], second[i + 1]));
        high = glm::max(high, glm::max(first[i], second[i + 1]));
    }
    return glm::distance(low, high);
}

/**
 * @brief One isolated minimum or a range obtained from three stationary seeds.
 */
struct Candidate {
    /**
     * @brief Parameter bounds, solver record and evaluated property at the first parameter.
     */
    double start_, end_, record_, value_;
};

/**
 * @brief Applies the one-variable value and parameter ordering of SmGlobalSolver.
 * @param hits Retained candidates.
 * @param next Incoming solution.
 * @param separation Maximum difference from the leading value.
 * @param bestSquared Running best squared solver value.
 */
void Insert(std::vector<Candidate>& hits, Candidate next, double separation, double& bestSquared) {
    const double square = next.record_ * next.record_;
    if (square < bestSquared) {
        bestSquared = square;
    } else if (next.record_ > std::sqrt(bestSquared) + separation) {
        return;
    }
    const bool range = next.start_ != next.end_;
    auto       it    = hits.begin();
    for (; it != hits.end(); ++it) {
        const double gap        = std::abs(it->record_ - next.record_);
        const double delta      = std::abs(it->start_ - next.start_);
        const bool   otherRange = it->start_ != it->end_;
        if (range == otherRange && gap <= 1.e-6 && delta <= 1.e-4 &&
            (!range || std::abs(it->end_ - next.end_) <= 1.e-4)) {
            if (next.record_ < it->record_) {
                *it = next;
            }
            return;
        }
        if (range) {
            if (it->start_ > next.start_ || (otherRange && delta < (1. + it->start_) * kZero)) {
                break;
            }
        } else if (gap > kZero ? it->record_ > next.record_ : it->start_ > next.start_) {
            break;
        }
    }
    hits.insert(it, next);
    while (hits.size() > 1 && std::abs(hits.back().record_ - hits.front().record_) > separation) {
        hits.pop_back();
    }
}

/**
 * @brief Searches each leaf from the five native property guesses.
 * @param cubic Polynomial controls.
 * @param property Squared speed or radius.
 * @param separation Solution retention tolerance.
 * @param hits Reusable candidate buffer.
 * @return Whether the partition was evaluated successfully.
 */
bool Search(
    const SpatialCubic&     cubic,
    CurveProperty           property,
    double                  separation,
    std::vector<Candidate>& hits) {
    hits.clear();
    double     bestSquared = std::numeric_limits<double>::max();
    const auto visit       = [&](glm::dvec2 range, double, std::span<const glm::dvec4>) {
        unsigned fixed = 0;
        for (const double fraction : {.5, 0., 1., .25, .75}) {
            const double seed = range.x + fraction * (range.y - range.x);
            const auto   hit  = LocalCubicMinimum(cubic, property, seed, range);
            if (!hit) {
                continue;
            }
            const auto [t, value, record] = *hit;
            if (std::abs(t - seed) <= kZero && ++fixed >= 3) {
                Insert(hits, {range.x, range.y, record, value}, separation, bestSquared);
                break;
            }
            Insert(hits, {t, t, record, value}, separation, bestSquared);
        }
    };
    static const auto         basis = Basis::Uniform(3);
    std::array<glm::dvec4, 4> poles;
    for (unsigned i = 0; i < 4; ++i) {
        poles[i] = glm::dvec4(cubic[i], 1.);
    }
    const auto curve = Curve::Create(*basis, poles);
    return curve && Detail::CurvePartition(15., visit).Build(*curve, {0., 1.}, 210.);
}

/**
 * @brief Tests the control extent, endpoint tangents and interior property candidates.
 * @param cubic Polygon with validated coordinates.
 * @param checked Also check the final pole and the minimum radius.
 * @param hits Candidate storage shared between spans.
 * @return Representation of the uncut cubic.
 */
Standing Classify(const SpatialCubic& cubic, bool checked, std::vector<Candidate>& hits) {
    if (CubicChordBound(cubic) <= kZone) {
        return Standing::CHORD;
    }
    const auto magnitude = [](Point p) {
        return std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)});
    };
    const auto& [a, b, c, d] = cubic;
    const auto   low         = glm::min(glm::min(a, b), glm::min(c, d));
    const auto   high        = glm::max(glm::max(a, b), glm::max(c, d));
    const double zero        = kZero * (1. + std::max(magnitude(low), magnitude(high)));
    if (magnitude(high - low) <= std::max(2. * kZone, zero)) {
        return Standing::CURVE;
    }

    // The pinned end-pole assertion repeats the start-pole comparison.
    if (glm::distance(a, b) <= kZero * (1. + magnitude(a)) ||
        (checked && glm::distance(c, d) <= kZero * (1. + magnitude(d)))) {
        return Standing::REFUSED;
    }
    const double size = BoxSize(cubic), tolerance = size / 10000.;
    if (!Search(cubic, CurveProperty::SPEED_SQUARED, size / 20., hits)) {
        return Standing::REFUSED;
    }
    for (const auto& hit : hits) {
        if (hit.start_ < 2. * kZero || 1. - hit.start_ < 2. * kZero) {
            continue;
        }
        const double t = hit.start_, s = 1. - t;
        const double speed = t == hit.end_
                                 ? std::sqrt(hit.value_)
                                 : glm::length(
                                       (-3. * (s * s)) * a + (3. * (s * s - 2. * t * s)) * b +
                                       (3. * (2. * t * s - t * t)) * c + (3. * (t * t)) * d);
        if (speed < tolerance) {
            return Standing::REFUSED;
        }
    }

    // AssertValid compares the initial sentinel before reading the radius solution.
    if (checked && (!Search(cubic, CurveProperty::RADIUS, size / 20., hits) ||
                    std::ranges::any_of(hits, [&](const auto& hit) {
                        return std::min(hit.value_, hit.record_) < tolerance;
                    }))) {
        return Standing::REFUSED;
    }
    return Standing::CURVE;
}

/**
 * @brief Rejects unresolved and folded chord pieces created by splitting.
 * @param cubic Child control polygon.
 * @return True for a resolvable chord with strictly increasing projected controls.
 */
bool Forward(const SpatialCubic& cubic) noexcept {
    const auto& [a, b, c, d] = cubic;
    const auto   direction   = d - a;
    const double first = glm::dot(b - a, direction), second = glm::dot(c - a, direction);
    return glm::length(direction) > kZone && 0. < first && first < second &&
           second < glm::dot(direction, direction);
}

/**
 * @brief Visits left children first and rolls back the entire result on a failed child.
 * @param cubic Original control polygon.
 * @param checked Enables the additional modeling checks.
 * @return Complete traversal, single refusal or empty for invalid coordinates.
 */
std::vector<CubicPiece> Partition(const SpatialCubic& cubic, bool checked) {
    if (!InRange(cubic)) {
        return {};
    }
    constexpr unsigned                   kDepth = std::numeric_limits<double>::digits;
    std::array<SpatialCubic, kDepth + 1> pending;
    std::array<unsigned, kDepth + 1>     levels;
    std::vector<Candidate>               hits;
    std::vector<CubicPiece>              result;
    pending[0]     = cubic;
    levels[0]      = 0;
    unsigned count = 1;
    while (count) {
        const auto&    piece    = pending[--count];
        const unsigned depth    = levels[count];
        const auto     standing = Classify(piece, checked, hits);
        if (standing == Standing::REFUSED && depth < kDepth) {
            const auto [first, second] = Halve(piece);
            pending[count]             = second;
            levels[count++]            = depth + 1;
            pending[count]             = first;
            levels[count++]            = depth + 1;
        } else if (
            standing == Standing::REFUSED ||
            (depth && standing == Standing::CHORD && !Forward(piece))) {
            return {
                {cubic, Standing::REFUSED}
            };
        } else {
            result.push_back({piece, standing});
        }
    }
    return result;
}
}

/**
 * @brief Projects the two interior poles onto the finite segment.
 * @param cubic Control polygon.
 * @return Maximum pole distance.
 */
double CubicChordBound(const SpatialCubic& cubic) noexcept {
    const auto& [a, b, c, d] = cubic;
    const auto   direction   = d - a;
    const double square      = glm::dot(direction, direction);
    const auto   distance    = [&](Point p) {
        const double t =
            square < 1.e-24 ? 0. : std::clamp(glm::dot(p - a, direction) / square, 0., 1.);
        return glm::distance(a + t * direction, p);
    };
    return std::max(distance(b), distance(c));
}

/**
 * @brief Checks a clamped unit-domain cubic without splitting it.
 * @param cubic Cartesian control polygon.
 * @return Verdict or no value outside the coordinate limits.
 */
std::optional<CubicStanding> ClassifyCubic(const SpatialCubic& cubic) {
    if (!InRange(cubic)) {
        return {};
    }
    std::vector<Candidate> hits;
    return Classify(cubic, false, hits);
}

/**
 * @brief Partitions with the original spline validity tests.
 * @param cubic Cartesian control polygon.
 * @return Ordered pieces with atomic rollback.
 */
std::vector<CubicPiece> CubicPieces(const SpatialCubic& cubic) {
    return Partition(cubic, false);
}

/**
 * @brief Also rejects singular ends and excessively tight bends.
 * @param cubic Cartesian control polygon.
 * @return Ordered pieces with atomic rollback.
 */
std::vector<CubicPiece> CubicPiecesChecked(const SpatialCubic& cubic) {
    return Partition(cubic, true);
}

}
