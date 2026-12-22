/**
 * @file profile.cc
 * @brief Restores walls between supported contours with different lengths and sampling.
 */

#include "repair.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>

namespace XOS::TS::SoupDoctor::Detail {
namespace {

/**
 * @brief Bounds discrepancies from storing a local plane or chord in single precision.
 * @param length Working tolerance on the component supporting the rim.
 * @param a First local corner.
 * @param b Second local corner.
 * @param c Third local corner.
 * @return Absolute threshold capped by the geometric length tolerance.
 */
double Roundoff(double length, Point a, Point b, Point c) {
    const auto scale = std::max({glm::dot(a, a), glm::dot(b, b), glm::dot(c, c)});
    return std::min(length, 2 * std::numeric_limits<float>::epsilon() * std::sqrt(scale));
}

/**
 * @brief Recognizes pieces of one end plane even when imported without polygon ancestry.
 * @param map Working coordinates and face ownership.
 * @param first Working face opposite the first side of a run.
 * @param next Working face opposite another side of that run.
 * @return True for a shared source or two coplanar, consistently oriented triangles.
 */
bool SameSupport(const PolygonMap& map, uint32_t first, uint32_t next) {
    if (first == UINT32_MAX || next == UINT32_MAX) {
        return false;
    }

    const auto& a = map.polygons_[first];
    const auto& b = map.polygons_[next];
    if (a.owner_ == UINT32_MAX || b.owner_ == UINT32_MAX) {
        return false;
    }
    if (a.owner_ == b.owner_) {
        return true;
    }
    if (a.ring_.size() != 3 || b.ring_.size() != 3) {
        return false;
    }

    /*
     * Imported triangles have no common source number. Compare each one to
     * the initial plane so that a series of small bends cannot accumulate.
     */
    const auto point  = [&](uint32_t vertex) { return Point(map.points_[vertex]); };
    const auto normal = [&](const Ring& ring) {
        const auto origin = point(ring[0]);
        return glm::cross(point(ring[1]) - origin, point(ring[2]) - origin);
    };
    const auto left = normal(a.ring_), right = normal(b.ring_);
    if (glm::dot(left, right) <= 0) {
        return false;
    }

    /*
     * Two narrow triangles can extrapolate very different planes at the
     * opposite end of the run. Use a long baseline across both triangles,
     * then choose the sample spanning the greatest area with that baseline.
     */
    const std::array samples{
        point(a.ring_[0]),
        point(a.ring_[1]),
        point(a.ring_[2]),
        point(b.ring_[0]),
        point(b.ring_[1]),
        point(b.ring_[2])};
    const auto origin  = samples.front();
    const auto squared = [](Point v) { return glm::dot(v, v); };
    const auto farthest =
        std::ranges::max_element(samples, {}, [&](Point p) { return squared(p - origin); });
    const auto base = *farthest - origin;
    Point      axis(0.);
    double     radius = 0.;
    for (const auto& sample : samples) {
        const auto candidate = glm::cross(base, sample - origin);
        if (squared(candidate) > squared(axis)) {
            axis = candidate;
        }
        radius = std::max(radius, squared(sample));
    }
    const auto threshold = std::min(
        map.Length(a.ring_.front()), 2 * std::numeric_limits<float>::epsilon() * std::sqrt(radius));
    const auto limit = glm::length(axis) * threshold;
    return limit > 0 && std::ranges::all_of(samples, [&](Point p) {
               return std::abs(glm::dot(axis, p - origin)) <= limit;
           });
}

/**
 * @brief Finds two runs of end faces separated by single connecting edges.
 * @param map Geometry and ancestry of the remaining faces.
 * @param sides Pairs of original endpoints and supporting face indices in rim order.
 * @return Starting slot and length of the first run, or zero length on ambiguity.
 */
std::pair<size_t, size_t> FindRun(const PolygonMap& map, std::span<const Edge> sides) {
    const auto count = sides.size();
    const auto owner = [&](size_t side) { return sides[side % count][1]; };
    const auto same  = [&](size_t a, size_t b) { return SameSupport(map, owner(a), owner(b)); };

    /*
     * No assumption about equal sampling density on the opposite profiles.
     * The two connectors must belong to neither of the supporting end planes.
     */
    size_t start = 0;
    while (start < count && (same(start, start + count - 1) || !same(start, start + 1))) {
        ++start;
    }
    if (start == count) {
        return {};
    }
    size_t length = 2;
    while (length < count && same(start, start + length)) {
        ++length;
    }
    if (length + 4 > count) {
        return {};
    }

    const auto opposite = start + length + 1;
    if (same(start, opposite)) {
        return {};
    }
    for (size_t side = opposite + 1; side < start + count - 1; ++side) {
        if (!same(opposite, side)) {
            return {};
        }
    }
    for (auto end : {start + length, start + count - 1}) {
        if (owner(end) == UINT32_MAX || same(start, end) || same(opposite, end)) {
            return {};
        }
    }
    return {start, length};
}

/**
 * @brief Locates creases while retaining every intermediate boundary sample.
 * @param map Source coordinates and model tolerance.
 * @param rim Rotated loop with the two end contours in reverse order.
 * @param last Offset of the last corner in this run.
 * @param reverse Traverse the second run from the end of the rim.
 * @param bends Receives offsets measured from the run's own starting point.
 */
void FindBends(const PolygonMap& map, const Ring& rim, size_t last, bool reverse, Ring& bends) {
    const auto point = [&](size_t slot) {
        return Point(map.points_[rim[reverse ? rim.size() - 1 - slot : slot]]);
    };
    bends.clear();
    bends.push_back(0);
    for (size_t slot = 1; slot < last; ++slot) {
        /*
         * Measure the sample against the chord from the last actual fold.
         * Backtracking or a near-zero span must never count as a straight run.
         */
        const auto a = point(bends.back()), b = point(slot), c = point(slot + 1);
        const auto chord     = c - a;
        const auto cross     = glm::cross(b - a, chord);
        const auto tolerance = Roundoff(map.Length(rim.front()), a, b, c);
        if (glm::dot(b - a, c - b) <= 0 ||
            glm::dot(cross, cross) > tolerance * tolerance * glm::dot(chord, chord)) {
            bends.push_back(slot);
        }
    }
    bends.push_back(last);
}

/**
 * @brief Checks that the paired bends describe convex planar wall segments and a true fold.
 * @param map Working coordinates and model tolerances.
 * @param rim Candidate loop starting on a connector.
 * @param lower Breakpoints on the forward run.
 * @param upper Breakpoints on the opposing run, measured from the end.
 * @return True only for an ordered strip without ambiguous or twisted quadrilaterals.
 */
bool Matches(const PolygonMap& map, const Ring& rim, const Ring& lower, const Ring& upper) {
    if (lower.size() < 3 || lower.size() != upper.size()) {
        return false;
    }

    /*
     * A draft changes both the wall direction and the length of the far edge.
     * Certify each patch independently before replacing any provisional cap.
     */
    const auto point  = [&](size_t slot) { return Point(map.points_[rim[slot]]); };
    const auto last   = rim.size() - 1;
    const auto origin = point(0);
    Point      base(0.);
    bool       folded = false;
    for (size_t i = 1; i < lower.size(); ++i) {
        const auto a = point(lower[i - 1]), b = point(lower[i]);
        const auto c = point(last - upper[i]), d = point(last - upper[i - 1]);
        const auto first     = glm::cross(b - a, d - a);
        const auto second    = glm::cross(d - c, b - c);
        const auto normal    = first + second;
        const auto magnitude = glm::length(normal);
        if (!(magnitude > 0)) {
            return false;
        }

        /*
         * Test both diagonals against the oriented area. Reject reversed,
         * degenerate and nonplanar pairings before the final contact audit.
         */
        const auto axis = normal / magnitude;
        const auto floor =
            map.Length(rim.front()) *
            std::max(
                {glm::length(b - a), glm::length(c - b), glm::length(d - c), glm::length(a - d)});
        if (glm::dot(axis, first) <= floor || glm::dot(axis, second) <= floor ||
            glm::dot(axis, glm::cross(c - b, a - b)) <= floor ||
            glm::dot(axis, glm::cross(a - d, c - d)) <= floor) {
            return false;
        }
        const auto tolerance = std::max(
            Roundoff(map.Length(rim.front()), a, b, d), Roundoff(map.Length(rim.front()), b, c, d));
        if (std::abs(glm::dot(first, c - a)) > magnitude * tolerance) {
            return false;
        }
        if (i == 1) {
            base = axis;
        } else {
            folded |=
                std::max(
                    std::abs(glm::dot(base, b - origin)), std::abs(glm::dot(base, c - origin))) >
                std::max(map.Length(rim.front()), tolerance);
        }
    }
    return folded;
}

}

/**
 * @brief Rebuilds only folded caps whose two surviving profiles determine the wall.
 * @param map Working polygons including newly traced caps.
 * @param firstCap Index of the first newly traced cap.
 * @param slots Consumed boundary links, all reset to UINT32_MAX by the walk.
 * @param sides Reusable buffer previously holding the open directed sides.
 * @param details Records the actual valences of replacement patches.
 */
void RestoreProfiles(
    PolygonMap&        map,
    size_t             firstCap,
    Ring&              slots,
    std::vector<Edge>& sides,
    RepairDetails&     details) {
    const auto end = map.polygons_.size();
    if (std::ranges::none_of(details.cap_sizes_, [](size_t n) { return n >= 6; })) {
        return;
    }

    /*
     * Reuse the boundary walk's vertex table and edge buffer instead of hashing
     * every incident side again. A shared rim vertex leaves an unmatched slot,
     * which rules out the ambiguous run.
     */
    sides.clear();
    for (size_t face = firstCap; face < end; ++face) {
        const auto& rim = map.polygons_[face].ring_;
        if (rim.size() < 6) {
            continue;
        }
        for (size_t side = 0; side < rim.size(); ++side) {
            slots[rim[(side + 1) % rim.size()]] = sides.size();
            sides.push_back({rim[side], UINT32_MAX});
        }
    }
    for (uint32_t face = 0; face < firstCap; ++face) {
        const auto& ring     = map.polygons_[face].ring_;
        auto        previous = ring.back();
        for (auto vertex : ring) {
            const auto slot = slots[previous];
            if (slot != UINT32_MAX && sides[slot][0] == vertex) {
                sides[slot][1] = face;
            }
            previous = vertex;
        }
    }

    Arena  scratch;
    Ring   lower{scratch.Resource()}, upper{scratch.Resource()};
    size_t offset = 0;
    for (size_t face = firstCap; face < end; ++face) {
        auto& cap = map.polygons_[face].ring_;
        if (cap.size() < 6) {
            continue;
        }
        const auto support = std::span(sides).subspan(offset, cap.size());
        offset += cap.size();
        const auto [start, length] = FindRun(map, support);
        if (!length) {
            continue;
        }

        /*
         * Restore the original starting corner when a proposed match fails.
         * Rotating a warped cap can change its physical modeling diagonal.
         */
        std::rotate(cap.begin(), cap.begin() + start, cap.end());
        FindBends(map, cap, length, false, lower);
        FindBends(map, cap, cap.size() - 2 - length, true, upper);
        if (!Matches(map, cap, lower, upper)) {
            std::rotate(cap.begin(), cap.end() - start, cap.end());
            continue;
        }

        /*
         * Move the loop out before appending faces, which may relocate the array.
         * Span consecutive samples without moving a point or splitting the end faces.
         */
        Ring rim = std::move(cap);
        for (size_t i = 1; i < lower.size(); ++i) {
            Ring strip{map.rings_->Resource()};
            strip.reserve(lower[i] - lower[i - 1] + upper[i] - upper[i - 1] + 2);
            strip.insert(strip.end(), rim.begin() + lower[i - 1], rim.begin() + lower[i] + 1);
            strip.insert(strip.end(), rim.end() - upper[i] - 1, rim.end() - upper[i - 1]);
            std::rotate(strip.begin(), std::ranges::min_element(strip), strip.end());
            if (i == 1) {
                details.cap_sizes_[face - firstCap] = strip.size();
                map.polygons_[face].ring_           = std::move(strip);
            } else {
                details.cap_sizes_.push_back(strip.size());
                map.polygons_.push_back({UINT32_MAX, std::move(strip)});
            }
        }
    }
}

}
