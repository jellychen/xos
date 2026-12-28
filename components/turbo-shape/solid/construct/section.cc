/**
 * @file section.cc
 * @brief Classifies polygon crossings and holes before any boundary records are allocated.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "section.h"
#include "planar-predicates.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <glm/geometric.hpp>
#include <glm/common.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using Point                = glm::dvec2;
constexpr double kRoundoff = 64. * std::numeric_limits<double>::epsilon();

/**
 * @brief Computes a signed twice-area about the local origin.
 * @param a First displacement.
 * @param b Second displacement.
 * @return Positive for counterclockwise order.
 */
double Cross(Point a, Point b) noexcept {
    return a.x * b.y - a.y * b.x;
}

/**
 * @brief Measures squared separation from a point to a finite segment.
 * @param p Query point.
 * @param a First endpoint.
 * @param b Last endpoint, different from the first.
 * @return Squared distance including endpoint projections.
 */
double Distance2(Point p, Point a, Point b) noexcept {
    const Point  d = b - a;
    const double t = std::clamp(glm::dot(p - a, d) / glm::dot(d, d), 0., 1.);
    const Point  r = (p - a) - t * d;
    return glm::dot(r, r);
}

/**
 * @brief Checks containment by a half-open ray crossing rule after boundary separation.
 * @param section Source normalized loops.
 * @param ring Index of the loop to test against.
 * @param p Representative from a different loop.
 * @return True if the point lies in the interior of this loop.
 */
bool Inside(const Section& section, unsigned ring, Point p) noexcept {
    bool in = false;
    for (auto i = section.offsets_[ring]; i < section.offsets_[ring + 1]; ++i) {
        const auto a = section.points_[i], b = section.points_[section.next_[i]];
        if ((a.y > p.y) != (b.y > p.y) && (Cross(b - a, p - a) > 0.) == (b.y > a.y)) {
            in = !in;
        }
    }
    return in;
}

}

/**
 * @brief Rejects crossing, pinched, overlapping or unresolved profile segments.
 * @param section Nonzero segments with self-indices marking open endpoints.
 * @return True when only consecutive segments touch at their prescribed endpoints.
 */
bool Separated(Section& section) {
    const auto&  p          = section.points_;
    const auto&  next       = section.next_;
    double       gap        = section.clearance_ * section.clearance_;
    const double threshold  = section.epsilon_ * section.epsilon_;
    const auto   span       = section.high_ - section.low_;
    const int    axis       = span.y > span.x ? 1 : 0;
    const auto   lowerBound = [&](unsigned i) { return std::min(p[i][axis], p[next[i]][axis]); };
    std::vector<unsigned> order;
    if (p.size() >= 48) {
        order.resize(p.size());
        std::iota(order.begin(), order.end(), 0u);
        std::sort(order.begin(), order.end(), [&](auto a, auto b) {
            return lowerBound(a) < lowerBound(b);
        });
    }
    for (unsigned u = 0; u < p.size(); ++u) {
        const auto i = order.empty() ? u : order[u];
        if (next[i] == i) {
            continue;
        }
        const auto a = p[i], b = p[next[i]], c = p[next[next[i]]];
        if (glm::dot(a - b, c - b) > 0.) {
            gap = std::min({gap, Distance2(a, b, c), Distance2(c, a, b)});
        }
        const Point low = glm::min(a, b), high = glm::max(a, b);
        for (unsigned v = u + 1; v < p.size(); ++v) {
            const auto j = order.empty() ? v : order[v];
            if (!order.empty()) {
                const auto delta = lowerBound(j) - high[axis];
                if (delta > 0. && delta * delta >= gap) {
                    break;
                }
            }
            if (j == next[j] || j == next[i] || i == next[j]) {
                continue;
            }
            const auto   d = p[j], e = p[next[j]];
            const auto   lower = glm::max(low - glm::max(d, e), glm::min(d, e) - high);
            const double bound = std::max(lower.x, lower.y);
            if (bound > 0 && bound * bound >= gap) {
                continue;
            }
            if ((Orientation(a, b, d) > 0.) != (Orientation(a, b, e) > 0.) &&
                (Orientation(d, e, a) > 0.) != (Orientation(d, e, b) > 0.)) {
                return false;
            }
            gap = std::min(
                {gap,
                 Distance2(a, d, e),
                 Distance2(b, d, e),
                 Distance2(d, a, b),
                 Distance2(e, a, b)});
        }
        if (!(gap > threshold)) {
            return false;
        }
    }
    section.clearance_ = std::sqrt(gap);
    return true;
}

namespace {
/**
 * @brief Appends one simple candidate loop and normalizes winding without moving its first point.
 * @param out Flattened profile data.
 * @param ring Exterior or hole vertices in input order.
 * @param hole True for an interior loop.
 * @return Status before the global crossing and nesting checks.
 */
BodyStatus Append(Section& out, std::span<const Point> ring, bool hole) {
    if (!ring.empty() && ring.front() == ring.back()) {
        ring = ring.first(ring.size() - 1);
    }
    if (ring.size() < 3) {
        return BodyStatus::INVALID_PROFILE;
    }
    const unsigned base = unsigned(out.points_.size());
    out.offsets_.push_back(base);
    out.points_.insert(out.points_.end(), ring.begin(), ring.end());
    double twice = 0.;
    for (unsigned i = 0; i < ring.size(); ++i) {
        const unsigned j = i + 1 == ring.size() ? 0 : i + 1;
        const auto     a = ring[i], b = ring[j];
        const double   length = glm::length(b - a);
        if (!(length > 0.) || !std::isfinite(length)) {
            return BodyStatus::INVALID_PROFILE;
        }
        out.low_       = glm::min(a, out.low_);
        out.high_      = glm::max(a, out.high_);
        out.clearance_ = std::min(out.clearance_, length);
        out.perimeter_ += length;
        twice += Cross(a - ring.front(), b - ring.front());
        out.next_.push_back(base + j);
    }
    if ((twice < 0.) != hole) {
        std::reverse(out.points_.begin() + base + 1, out.points_.end());
    }
    return BodyStatus::SUCCESS;
}
}

/**
 * @brief Finds the smallest enclosing ring after rejecting intersections and near contacts.
 * @param rings Unordered cycles without repeated endpoints.
 * @param margin Minimum separation in model units.
 * @param parent Enclosing index or the ring count for exterior cycles.
 * @param areas Signed polygon areas in input order.
 * @return True for a strictly nested forest.
 */
bool NestLoops(
    std::span<const std::vector<glm::dvec2>> rings,
    double                                   margin,
    std::vector<unsigned>&                   parent,
    std::vector<double>&                     areas) {
    if (rings.empty() || !(margin >= 0.)) {
        return false;
    }
    Section all;
    all.low_         = Point(std::numeric_limits<double>::infinity());
    all.high_        = -all.low_;
    all.clearance_   = all.low_.x;
    all.epsilon_     = margin;
    const auto count = unsigned(rings.size());
    areas.resize(count);
    parent.assign(count, count);
    std::vector<std::pair<Point, Point>> bounds(count);
    for (unsigned i = 0; i < count; ++i) {
        const auto& ring = rings[i];
        if (ring.size() < 3 || ring.front() == ring.back() ||
            ring.size() > UINT32_MAX - all.points_.size() ||
            Append(all, ring, false) != BodyStatus::SUCCESS) {
            return false;
        }
        auto& [lo, hi] = bounds[i];
        lo = hi    = ring.front();
        double sum = 0.;
        for (std::size_t j = 1; j < ring.size(); ++j) {
            lo = glm::min(lo, ring[j]);
            hi = glm::max(hi, ring[j]);
            sum += Cross(ring[j - 1] - ring.front(), ring[j] - ring.front());
        }
        if (!(std::abs(sum) > margin * margin)) {
            return false;
        }
        areas[i] = .5 * sum;
    }
    all.offsets_.push_back(unsigned(all.points_.size()));
    if (!Separated(all)) {
        return false;
    }

    /*
     * Once cycles are disjoint a single witness fixes containment. Compare
     * bounds first to avoid point-in-polygon walks for disjoint profiles.
     */
    for (unsigned i = 0; i < count; ++i) {
        auto best = std::numeric_limits<double>::infinity();
        for (unsigned j = 0; j < count; ++j) {
            const auto size = std::abs(areas[j]);
            if (size >= best || size <= std::abs(areas[i]) ||
                glm::any(glm::lessThan(bounds[i].first, bounds[j].first)) ||
                glm::any(glm::greaterThan(bounds[i].second, bounds[j].second))) {
                continue;
            }
            if (Inside(all, j, rings[i].front())) {
                best      = size;
                parent[i] = j;
            }
        }
    }
    return true;
}

/**
 * @brief Checks strict material coverage between validated regions in the same coordinates.
 * @param sheet Finite cutting tool.
 * @param patch Complete region needed to close a cut.
 * @return True if the patch is inside the tool and their boundaries are disjoint.
 */
bool CoversSection(const Section& sheet, const Section& patch) {
    /*
     * Use the profile clearance sweep over both sets of cycles. This excludes
     * a concave tool crossing the patch even if every patch corner is inside it.
     */
    Section combined;
    combined.low_       = glm::min(sheet.low_, patch.low_);
    combined.high_      = glm::max(sheet.high_, patch.high_);
    combined.clearance_ = std::min(sheet.clearance_, patch.clearance_);
    combined.epsilon_   = std::max(sheet.epsilon_, patch.epsilon_);
    combined.points_    = sheet.points_;
    combined.points_.insert(combined.points_.end(), patch.points_.begin(), patch.points_.end());
    combined.next_ = sheet.next_;
    for (auto next : patch.next_) {
        combined.next_.push_back(unsigned(sheet.points_.size()) + next);
    }
    if (!Separated(combined)) {
        return false;
    }

    /*
     * With disjoint boundaries, one material witness and one witness per
     * tool hole suffice. A hole inside an empty patch bore is harmless.
     */
    const auto material = [](const Section& region, Point point) {
        for (unsigned i = 0; i + 1 < region.offsets_.size(); ++i) {
            if (Inside(region, i, point) != (i == 0)) {
                return false;
            }
        }
        return true;
    };
    if (!material(sheet, patch.points_.front())) {
        return false;
    }
    for (unsigned i = 1; i + 1 < sheet.offsets_.size(); ++i) {
        if (material(patch, sheet.points_[sheet.offsets_[i]])) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Validates the frame, separates loops and computes exact polygon moments locally.
 * @param outer Exterior ring, optionally closed.
 * @param holes Interior rings, optionally closed.
 * @param frame Orthonormal sketch basis.
 * @param section Empty output scratch.
 * @return Status including geometric ambiguity and invalid nesting.
 */
BodyStatus PrepareLoops(
    std::span<const Point>              outer,
    std::span<const std::vector<Point>> holes,
    const PlaneForm&                    frame,
    Section&                            section) {
    const auto& x = frame.du_;
    const auto& y = frame.dv_;
    if (!(std::abs(glm::dot(x, x) - 1.) < 1e-12 && std::abs(glm::dot(y, y) - 1.) < 1e-12 &&
          std::abs(glm::dot(x, y)) < 1e-12 && std::isfinite(glm::length(frame.origin_)))) {
        return BodyStatus::INVALID_FRAME;
    }
    if (outer.size() < 3) {
        return BodyStatus::INVALID_PROFILE;
    }
    if (holes.size() > 64) {
        return BodyStatus::LIMIT;
    }
    std::size_t total = outer.size();
    for (const auto& ring : holes) {
        if (ring.size() > 4097 || total > 4161) {
            return BodyStatus::LIMIT;
        }
        total += ring.size();
    }
    if (total > 4097 + holes.size()) {
        return BodyStatus::LIMIT;
    }
    section.frame_     = frame;
    section.frame_.du_ = glm::normalize(x);
    section.normal_    = glm::normalize(glm::cross(x, y));
    section.frame_.dv_ = glm::cross(section.normal_, section.frame_.du_);
    section.points_.reserve(total);
    section.next_.reserve(total);
    section.offsets_.reserve(holes.size() + 2);
    section.low_ = section.high_ = outer.front();
    section.clearance_           = std::numeric_limits<double>::max();
    auto status                  = Append(section, outer, false);
    if (status != BodyStatus::SUCCESS) {
        return status;
    }
    for (const auto& ring : holes) {
        status = Append(section, ring, true);
        if (status != BodyStatus::SUCCESS) {
            return status;
        }
    }
    if (section.points_.size() > 4096) {
        return BodyStatus::LIMIT;
    }
    section.offsets_.push_back(unsigned(section.points_.size()));
    const auto   span  = section.high_ - section.low_;
    const double scale = std::max(span.x, span.y);
    if (!(scale > 1e-70 && scale < 1e70)) {
        return BodyStatus::PRECISION;
    }
    section.epsilon_ = kRoundoff * scale;
    if (!Separated(section)) {
        return BodyStatus::INTERSECTION;
    }

    /*
     * With contact excluded a single representative determines containment of the whole ring.
     */
    for (unsigned i = 1; i + 1 < section.offsets_.size(); ++i) {
        const auto p = section.points_[section.offsets_[i]];
        for (unsigned j = 0; j + 1 < section.offsets_.size(); ++j) {
            if (i != j && Inside(section, j, p) != (j == 0)) {
                return BodyStatus::INVALID_HOLE;
            }
        }
    }

    /*
     * Translate the shoelace formula to keep small parts far from the origin accurate.
     */
    const Point origin = section.points_.front();
    for (unsigned i = 0; i < section.points_.size(); ++i) {
        const auto a = section.points_[i] - origin, b = section.points_[section.next_[i]] - origin;
        const double weight = Cross(a, b);
        section.area_ += weight;
        section.centroid_ += weight * (a + b);
    }
    if (!(section.area_ > section.epsilon_ * section.perimeter_)) {
        return BodyStatus::INVALID_PROFILE;
    }
    section.centroid_ = origin + section.centroid_ / (3. * section.area_);
    section.area_ *= .5;
    return BodyStatus::SUCCESS;
}

/**
 * @brief Builds a validated boundary and its constrained triangulation.
 * @param region User-supplied rings and orthogonal frame.
 * @param section Initially empty destination.
 * @return First diagnostic from profile validation or filling.
 */
BodyStatus PrepareSection(const Region& region, Section& section) {
    const auto status = PrepareLoops(region.outer_, region.holes_, region.frame_, section);
    if (status != BodyStatus::SUCCESS) {
        return status;
    }
    return FillSection(section) ? BodyStatus::SUCCESS : BodyStatus::TOPOLOGY;
}
}

}
