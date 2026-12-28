/**
 * @file profile.cc
 * @brief Creates a common indexed boundary for nonzero-winding fills and their caps.
 */

#include "profile.h"
#include "sampling.h"
#include "validation.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <unordered_map>
#include <utility>
#include <vector>

#include <clipper2/clipper.h>

namespace XOS::Font::Detail {
namespace {

/**
 * @brief Choose an integer grid relative to the run's coordinates.
 * @param outline Absolute commands, including active controls.
 * @return Model units per grid step, zero for nonfinite or empty geometry.
 */
double GridStep(std::span<const Curve> outline) noexcept {
    /*
     * Limit coordinates to 29 magnitude bits to keep integer cross products in range.
     * The control hull bounds all intermediate samples.
     */
    constexpr double kGridRadius = 1U << 29;
    double           extent      = 0.0;
    for (const auto& curve : outline) {
        /*
         * Check all stored points before any floating-to-integer conversion.
         */
        for (const auto point : {curve.end_, curve.first_, curve.second_}) {
            if (!std::isfinite(point.x_) || !std::isfinite(point.y_)) {
                return 0.0;
            }
            extent = std::max({extent, std::abs(point.x_), std::abs(point.y_)});
        }
    }
    return extent <= std::numeric_limits<double>::max() / 8.0 ? extent / kGridRadius : 0.0;
}

/**
 * @brief Open the silhouette with a circular tool, preserving the cycle count.
 * @param paths Nonzero union in grid coordinates.
 * @param delta Positive tool radius in grid steps.
 * @param tolerance Preferred arc deviation in grid steps.
 * @return Trimmed cycles or an empty result if the tool removes a stroke or counter.
 * @throws std::bad_alloc If offset storage cannot grow.
 * @throws std::length_error If a contour exceeds container capacity.
 */
Clipper2Lib::Paths64
RoundCorners(const Clipper2Lib::Paths64& paths, double delta, double tolerance) {
    /*
     * Use at least four chords per quadrant. Offset the entire filled domain so
     * counters expand during erosion and contract again during dilation.
     */
    const double arc   = std::min(tolerance, delta * (1 - std::cos(std::numbers::pi / 16)));
    auto         inner = Clipper2Lib::InflatePaths(
        paths, -delta, Clipper2Lib::JoinType::Round, Clipper2Lib::EndType::Polygon, 2.0, arc);
    if (inner.size() != paths.size()) {
        return {};
    }

    /*
     * Straight-through samples cannot be allowed to split the rim alone.
     */
    auto outer = Clipper2Lib::InflatePaths(
        inner, delta, Clipper2Lib::JoinType::Round, Clipper2Lib::EndType::Polygon, 2.0, arc);
    if (outer.size() != paths.size()) {
        return {};
    }
    for (auto& path : outer) {
        path = Clipper2Lib::TrimCollinear(path);
    }
    return outer;
}

/**
 * @brief Pack the signed grid coordinates into a unique lookup key.
 * @param point Grid point with at most 30 magnitude bits per axis.
 * @return Concatenated coordinate bit patterns.
 */
std::uint64_t PointKey(const Clipper2Lib::Point64& point) noexcept {
    return (static_cast<std::uint64_t>(point.x) << 32) | static_cast<std::uint32_t>(point.y);
}

/**
 * @brief Recover cap triangles in the original vertex numbering and verify every boundary fan.
 * @param paths Oriented cycles in the selected sweep direction.
 * @param ids Original grid points mapped to shared boundary indices.
 * @param rotated True if the sweep input was rotated counterclockwise by a quarter turn.
 * @param profile Original boundary with replaceable cap triangles.
 * @return True only for a complete, consistently oriented triangulation.
 * @throws std::bad_alloc If triangulation or audit storage cannot grow.
 * @throws std::length_error If a geometry buffer exceeds container capacity.
 */
bool FillCap(
    const Clipper2Lib::Paths64&                        paths,
    const std::unordered_map<std::uint64_t, unsigned>& ids,
    bool                                               rotated,
    Profile&                                           profile) {
    /*
     * Triangulate outer and inner cycles together so counters remain open.
     */
    Clipper2Lib::Paths64 triangles;
    try {
        if (Clipper2Lib::Triangulate(paths, triangles) != Clipper2Lib::TriangulateResult::success) {
            return false;
        }
    } catch (const char*) {
        /*
         * Clipper2 2.0.1 also reports some sweep failures with a string literal.
         * Retry the alternate axis while leaving allocation exceptions untouched.
         */
        return false;
    }
    profile.triangles_.clear();
    profile.triangles_.reserve(triangles.size());
    for (const auto& triangle : triangles) {
        /*
         * Constrained triangles must use three existing rim positions.
         */
        std::array<unsigned, 3> face;
        if (triangle.size() != 3) {
            return false;
        }
        for (int i = 0; i < 3; ++i) {
            /*
             * An inserted vertex would also require splitting the adjacent wall.
             */
            const auto& point = triangle[i];
            const auto  key   = rotated ? PointKey({point.y, -point.x}) : PointKey(point);
            const auto  id    = ids.find(key);
            if (id == ids.end()) {
                return false;
            }
            face[i] = id->second;
        }

        /*
         * Normalize the top cap winding in the final coordinate system.
         */
        const auto&  points = profile.points_;
        const double area =
            Cross(points[face[1]] - points[face[0]], points[face[2]] - points[face[0]]);
        if (!std::isfinite(area) || area == 0.0) {
            return false;
        }
        if (area < 0.0) {
            std::swap(face[1], face[2]);
        }
        profile.triangles_.push_back(face);
    }
    return IsValidProfile(profile);
}

/**
 * @brief Assign the same indices to the cap and all side layers.
 * @param paths Oriented nonzero-fill cycles.
 * @param step Model units per grid coordinate.
 * @return Verified domain or no value if constraints cannot be recovered.
 * @throws std::bad_alloc If triangulation storage cannot grow.
 * @throws std::length_error If a geometry buffer exceeds container capacity.
 */
std::optional<Profile> TriangulateProfile(const Clipper2Lib::Paths64& paths, double step) {
    /*
     * Keep the library's integer coordinates as keys so adjacent faces never need
     * tolerance-based welding. A point shared by two rings would pinch the wall.
     */
    std::size_t count = 0;
    for (const auto& path : paths) {
        count += path.size();
    }
    if (count == 0 || count >= std::numeric_limits<unsigned>::max()) {
        return std::nullopt;
    }

    /*
     * Size all parallel buffers once before numbering the rings.
     */
    std::unordered_map<std::uint64_t, unsigned> ids;
    Profile                                     profile;
    ids.reserve(count);
    profile.points_.reserve(count);
    profile.next_.reserve(count);
    for (const auto& path : paths) {
        if (path.size() < 3) {
            return std::nullopt;
        }

        /*
         * Successors are consecutive except for the closing edge of each ring.
         */
        const auto first = static_cast<unsigned>(ids.size());
        for (const auto& point : path) {
            if (!ids.emplace(PointKey(point), static_cast<unsigned>(ids.size())).second) {
                return std::nullopt;
            }
            profile.points_.emplace_back(point.x * step, point.y * step);
            profile.next_.push_back(static_cast<unsigned>(ids.size()));
        }
        profile.next_.back() = first;
    }

    if (FillCap(paths, ids, false, profile)) {
        return profile;
    }

    /*
     * Sweep ordering can leave a broken fan on nearly aligned strokes. Change
     * the sweep axis before adjusting any geometry. A quarter turn is exact on
     * the integer grid and the cap still references the original model points.
     */
    auto rotated = paths;
    for (auto& path : rotated) {
        for (auto& point : path) {
            point = {-point.y, point.x};
        }
    }
    if (!FillCap(rotated, ids, true, profile)) {
        return std::nullopt;
    }
    return profile;
}

/**
 * @brief Partition a long line at empty vertical strips after the nonzero union.
 * @param paths Oriented cycles, including holes and overlapping horizontal extents.
 * @return Disjoint groups or an empty list to keep the original batch.
 * @throws std::bad_alloc If temporary partition storage cannot grow.
 * @throws std::length_error If the group count exceeds container capacity.
 */
std::vector<Clipper2Lib::Paths64> Partition(const Clipper2Lib::Paths64& paths) {
    /*
     * Keep small profiles on the allocation-free dispatch path. For long lines
     * the cost of a single offset and triangulation grows faster than the sort.
     */
    constexpr std::size_t kBatchThreshold = 64;
    if (paths.size() < kBatchThreshold) {
        return {};
    }

    /*
     * A counter always overlaps its enclosing contour in X. Taking the running
     * maximum also keeps transitive overlaps and exactly touching bounds together.
     */
    std::vector<std::pair<std::int64_t, std::size_t>> order;
    order.reserve(paths.size());
    for (std::size_t i = 0; i < paths.size(); ++i) {
        order.emplace_back(Clipper2Lib::GetBounds(paths[i]).left, i);
    }
    std::sort(order.begin(), order.end());
    std::vector<Clipper2Lib::Paths64> groups;
    auto                              right = std::numeric_limits<std::int64_t>::lowest();
    for (const auto& [left, index] : order) {
        if (left > right || groups.empty()) {
            groups.emplace_back();
        }
        groups.back().push_back(paths[index]);
        right = std::max(right, Clipper2Lib::GetBounds(paths[index]).right);
    }
    if (groups.size() < 2) {
        return {};
    }
    return groups;
}

/**
 * @brief Assemble separated runs at a single shared opening radius.
 * @param groups Nonempty sets of complete cycles separated on the X axis.
 * @param step Model units per grid coordinate.
 * @param delta Opening radius in grid steps, zero for an unchanged silhouette.
 * @param tolerance Arc deviation in grid steps.
 * @return Verified complete cap or no value when any group needs a smaller radius.
 * @throws std::bad_alloc If offset or triangulation allocation fails.
 * @throws std::length_error If a geometry buffer exceeds container capacity.
 */
std::optional<Profile> JoinGroups(
    const std::vector<Clipper2Lib::Paths64>& groups,
    double                                   step,
    double                                   delta,
    double                                   tolerance) {
    /*
     * Stop at the first failed group so a single narrow stroke does not require
     * offsetting and triangulating every other glyph on each retry.
     */
    Profile joined;
    double  right = std::numeric_limits<double>::lowest();
    for (const auto& group : groups) {
        const auto part = delta > 0
                              ? TriangulateProfile(RoundCorners(group, delta, tolerance), step)
                              : TriangulateProfile(group, step);
        if (!part ||
            part->points_.size() >= std::numeric_limits<unsigned>::max() - joined.points_.size()) {
            return std::nullopt;
        }

        /*
         * Require a strict gap even after the two rounded integer offsets.
         * Thus no cap can contain or contact any point of an earlier group.
         */
        const auto bounds = std::ranges::minmax_element(part->points_, {}, &Point::x_);
        if (bounds.min->x_ <= right) {
            return std::nullopt;
        }
        right = bounds.max->x_;

        /*
         * Preserve all directed seams and share exactly the original cap indices.
         */
        const auto base = static_cast<unsigned>(joined.points_.size());
        joined.points_.insert(joined.points_.end(), part->points_.begin(), part->points_.end());
        for (const auto next : part->next_) {
            joined.next_.push_back(base + next);
        }
        for (const auto& [a, b, c] : part->triangles_) {
            joined.triangles_.push_back({base + a, base + b, base + c});
        }
    }

    /*
     * Recheck the combined boundaries after integer rounding and index rebasing.
     */
    if (!IsValidProfile(joined)) {
        return std::nullopt;
    }
    return joined;
}

/**
 * @brief Fit a planar opening to a filled domain without losing boundary cycles.
 * @param paths Union or repaired union in integer grid coordinates.
 * @param step Model units per grid coordinate.
 * @param radius Requested corner radius in model units.
 * @param tolerance Arc deviation in model units.
 * @return Verified fill or no value if the original boundary itself needs repair.
 * @throws std::bad_alloc If offset or triangulation allocation fails.
 * @throws std::length_error If a geometry buffer exceeds container capacity.
 */
std::optional<Profile>
FitProfile(const Clipper2Lib::Paths64& paths, double step, double radius, double tolerance) {
    /*
     * Work from the original paths each time so retries do not accumulate drift.
     * An opening wider than the text height cannot retain an interior.
     */
    const auto groups = Partition(paths);
    for (double delta = radius / step; delta >= 2; delta *= 0.5) {
        auto profile = groups.empty()
                           ? TriangulateProfile(RoundCorners(paths, delta, tolerance / step), step)
                           : JoinGroups(groups, step, delta, tolerance / step);
        if (profile) {
            profile->corner_radius_ = delta * step;
            profile->tolerance_     = tolerance;
            return profile;
        }
    }
    auto profile = groups.empty() ? TriangulateProfile(paths, step)
                                  : JoinGroups(groups, step, 0.0, tolerance / step);
    if (profile) {
        profile->tolerance_ = tolerance;
    }
    return profile;
}

}

/**
 * @brief Construct a reusable fill, reducing only settings that cannot preserve its topology.
 * @param outline Absolute path commands borrowed during sampling.
 * @param options Sampling and planar opening settings.
 * @return Verified domain or no value for invalid input or an irrecoverable fill.
 * @throws std::bad_alloc If path or profile storage cannot grow.
 * @throws std::length_error If the outline exceeds container capacity.
 */
std::optional<Profile> BuildProfile(std::span<const Curve> outline, const Extrusion& options) {
    /*
     * Require a current point and a representable grid before sampling.
     */
    const double step = GridStep(outline);
    if (!(step > 0.0) || !std::isfinite(options.tolerance_) || options.tolerance_ < 0.0 ||
        !std::isfinite(options.curvature_threshold_) || options.curvature_threshold_ < 0.0 ||
        options.max_curve_segments_ == 0 || !std::isfinite(options.corner_radius_) ||
        options.corner_radius_ < 0.0 || outline.empty() || outline.front().verb_ != Verb::MOVE) {
        return std::nullopt;
    }

    /*
     * Base automatic sampling on height so adding more text does not coarsen glyphs.
     */
    double height = 0.0;
    for (const auto& curve : outline) {
        height = std::max(
            {height,
             std::abs(curve.end_.y_),
             std::abs(curve.first_.y_),
             std::abs(curve.second_.y_)});
    }
    const double tolerance =
        std::max(step, options.tolerance_ > 0 ? options.tolerance_ : height / 1024.0);

    /*
     * A single chord across a closed curve may collapse its entire fill. Retry
     * with automatic subdivision before declaring the input empty.
     */
    auto paths = Flatten(outline, options, tolerance, step);
    if (paths.empty() && (options.curve_segments_ != 0 || options.curvature_threshold_ > 0.0)) {
        /*
         * Preserve the hard cap during recovery.
         */
        auto automatic                 = options;
        automatic.curve_segments_      = 0;
        automatic.curvature_threshold_ = 0;
        paths                          = Flatten(outline, automatic, tolerance, step);
    }
    if (paths.empty()) {
        return std::nullopt;
    }

    /*
     * Bound the initial tool by the extent even for an oversized user request.
     */
    const double radius = std::min(options.corner_radius_, height);
    if (auto profile = FitProfile(paths, step, radius, tolerance)) {
        return profile;
    }

    /*
     * A point contact would extrude into a nonmanifold vertical edge. Separate
     * touching branches by a few grid steps and retry the complete domain audit.
     */
    for (const double delta : {-4.0, 4.0, -32.0, 32.0}) {
        auto repaired = Clipper2Lib::InflatePaths(
            paths, delta, Clipper2Lib::JoinType::Miter, Clipper2Lib::EndType::Polygon);
        for (auto& path : repaired) {
            path = Clipper2Lib::TrimCollinear(path);
        }
        if (auto profile = FitProfile(repaired, step, radius, tolerance)) {
            return profile;
        }
    }
    return std::nullopt;
}

}
