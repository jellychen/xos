/**
 * @file extrusion.cc
 * @brief Insets the two caps and joins their matching rings with rounded, shared seams.
 */

#include "extrusion.h"
#include "profile.h"
#include "validation.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

namespace XOS::Font {
namespace {

using Detail::Cross;
using Detail::Profile;

/**
 * @brief Find the inward movement at a corner of an oriented contour.
 * @param incoming Edge directed into the corner.
 * @param outgoing Edge directed away from the corner.
 * @param radius Requested perpendicular inset in model units.
 * @return Left miter displacement capped at four radii near sharp tips.
 */
Point Inset(Point incoming, Point outgoing, double radius) noexcept {
    /*
     * Left normals point into material on both outer contours and holes.
     * Their bisector intersects both offset lines at the requested distance.
     */
    const Point left =
        (1.0 / std::hypot(incoming.x_, incoming.y_)) * Point{-incoming.y_, incoming.x_};
    const Point right =
        (1.0 / std::hypot(outgoing.x_, outgoing.y_)) * Point{-outgoing.y_, outgoing.x_};
    const Point  sum    = left + right;
    const double length = std::hypot(sum.x_, sum.y_);
    if (!(length > 0.0)) {
        return {};
    }
    return (radius * std::min(4.0, 2.0 / length) / length) * sum;
}

/**
 * @brief Reduce local offsets until the projected cap and rim form a positive tiling.
 * @param profile Verified cap with material on the left of each edge.
 * @param radius Maximum model-space inset.
 * @return One inward displacement per rim vertex or an empty buffer on failure.
 * @throws std::bad_alloc If displacement storage cannot grow.
 * @throws std::length_error If the profile exceeds container capacity.
 */
std::vector<Point> FitRim(const Profile& profile, double radius) {
    /*
     * Maintain one displacement per original sample. Independent offsets of whole
     * contours could split a stroke and change the number of vertices between rings.
     */
    const auto&        points = profile.points_;
    const auto&        next   = profile.next_;
    std::vector<Point> motion(points.size());
    for (unsigned i = 0; i < points.size(); ++i) {
        /*
         * The successor supplies the corner between two consecutive directed edges.
         */
        const unsigned j = next[i];
        motion[j]        = Inset(points[j] - points[i], points[next[j]] - points[j], radius);
    }

    /*
     * Reduce all conflicting corners simultaneously. Positive cap faces and two
     * positive projected triangles per rim edge preserve the original filled domain.
     * A bounded iteration count rejects unrepresentable offsets at extreme scales.
     */
    constexpr unsigned kMaxPasses = 128;
    std::vector<bool>  shrink(points.size());
    for (unsigned pass = 0; pass < kMaxPasses; ++pass) {
        std::fill(shrink.begin(), shrink.end(), false);
        for (const auto& [a, b, c] : profile.triangles_) {
            /*
             * Leave an area margin so thin strokes retain a usable cap.
             */
            const auto   ab   = points[b] - points[a];
            const auto   ac   = points[c] - points[a];
            const auto   base = points[a] + motion[a];
            const double area = Cross(points[b] + motion[b] - base, points[c] + motion[c] - base);
            if (!(area > 0.05 * Cross(ab, ac))) {
                shrink[a] = shrink[b] = shrink[c] = true;
            }
        }
        for (unsigned i = 0; i < points.size(); ++i) {
            /*
             * At the outer edge both miters point left. Testing both again on the
             * inset edge covers every interpolated ring by linearity of the cross product.
             */
            const unsigned j    = next[i];
            const auto     edge = points[j] + motion[j] - (points[i] + motion[i]);
            if (!(Cross(edge, motion[i]) > 0.0 && Cross(edge, motion[j]) > 0.0)) {
                shrink[i] = shrink[j] = true;
            }
        }
        if (std::find(shrink.begin(), shrink.end(), true) == shrink.end()) {
            return motion;
        }
        for (unsigned i = 0; i < points.size(); ++i) {
            if (shrink[i]) {
                motion[i] = 0.5 * motion[i];
            }
        }
    }
    return {};
}

/**
 * @brief Append one boundary layer and join it to its predecessor.
 * @param profile Original oriented cycles.
 * @param motion Per-vertex inset, empty for a straight extrusion.
 * @param fraction Fraction of the full inset at this height.
 * @param z Model height, strictly greater than the preceding layer.
 * @param mesh Destination with all previous layers in ascending height order.
 * @return False if rounding would collapse a layer or its projected triangles.
 * @throws std::bad_alloc If surface storage cannot grow.
 * @throws std::length_error If the mesh exceeds container capacity.
 */
bool AppendLayer(
    const Profile&         profile,
    std::span<const Point> motion,
    double                 fraction,
    double                 z,
    Mesh&                  mesh) {
    /*
     * All layers reuse the cap's local indices. The initial layer has no lower neighbor.
     */
    const auto base = static_cast<unsigned>(mesh.positions_.size());
    if (!std::isfinite(z) || (base != 0 && !(z > mesh.positions_.back()[2]))) {
        return false;
    }
    for (unsigned i = 0; i < profile.points_.size(); ++i) {
        /*
         * Preserve the original silhouette at the tangent to the straight wall.
         */
        const Point point =
            motion.empty() ? profile.points_[i] : profile.points_[i] + fraction * motion[i];
        if (!std::isfinite(point.x_) || !std::isfinite(point.y_)) {
            return false;
        }
        mesh.positions_.push_back({point.x_, point.y_, z});
    }
    if (base == 0) {
        return true;
    }

    /*
     * Nonzero horizontal edges and a strictly positive height difference guarantee
     * two nondegenerate triangles per quad, including the vertical wall.
     */
    const auto lower = base - static_cast<unsigned>(profile.points_.size());
    for (unsigned i = 0; i < profile.next_.size(); ++i) {
        /*
         * Following the lower edge first puts the normal to the right of the cycle.
         */
        const unsigned j = profile.next_[i];
        const auto&    a = mesh.positions_[base + i];
        const auto&    b = mesh.positions_[base + j];
        if (a[0] == b[0] && a[1] == b[1]) {
            return false;
        }
        mesh.triangles_.push_back({lower + i, lower + j, base + j});
        mesh.triangles_.push_back({lower + i, base + j, base + i});
    }
    return true;
}

/**
 * @brief Resolve the smallest uniform chord count meeting the quarter-circle sagitta target.
 * @param radius Effective rim depth in model units.
 * @param tolerance Positive chord deviation in model units.
 * @param requested Explicit count or zero to derive it from tolerance.
 * @return Zero for straight walls or a bounded count for a sampled rim.
 */
unsigned RimSegments(double radius, double tolerance, unsigned requested) noexcept {
    if (radius == 0.0) {
        return 0;
    }
    if (requested != 0) {
        return requested;
    }

    /*
     * A round rim needs at least two chords to distinguish it from a chamfer.
     * The half-angle formula avoids cancellation for small deviations.
     */
    const double angle = 2.0 * std::asin(std::sqrt(0.5 * std::min(1.0, tolerance / radius)));
    if (angle <= std::numbers::pi / 1024.0) {
        return 256;
    }
    return std::max(2U, static_cast<unsigned>(std::ceil(std::numbers::pi / (4.0 * angle))));
}

/**
 * @brief Sweep the two quarter circles in order from the bottom cap to the top cap.
 * @param profile Planar filled domain.
 * @param half Half the requested depth.
 * @param radius Positive vertical rim depth clamped to half the extrusion.
 * @param insetLimit Maximum horizontal inset after any retries.
 * @param segments Chord count on each side.
 * @param mesh Empty destination with capacity reserved for the layers.
 * @return True if every layer has a representable positive separation.
 * @throws std::bad_alloc If rim or mesh allocation fails.
 * @throws std::length_error If the mesh exceeds container capacity.
 */
bool RoundLayers(
    const Profile& profile,
    double         half,
    double         radius,
    double         insetLimit,
    unsigned       segments,
    Mesh&          mesh) {
    /*
     * Only the XY offset shrinks at narrow features. Shared Z stations keep both
     * caps planar and the full thickness constant along the run.
     */
    const auto motion = FitRim(profile, insetLimit);
    if (motion.empty()) {
        return false;
    }

    /*
     * Sample from the tangent toward each cap. Evaluate the exact endpoints so
     * mirrored layers share a single equator when the straight wall disappears.
     */
    const double step  = std::numbers::pi / (2.0 * segments);
    const int    count = static_cast<int>(segments);
    for (int side : {-1, 1}) {
        for (int i = side < 0 ? count : 0; i >= 0 && i <= count; i += side) {
            if (side > 0 && i == 0 && radius == half) {
                continue;
            }

            /*
             * A unit circle centered one radius inward from the side wall.
             */
            const double angle  = i * step;
            const double inset  = i == count ? 1.0 : 1.0 - std::cos(angle);
            const double height = i == count ? half : (half - radius) + radius * std::sin(angle);
            if (!AppendLayer(profile, motion, inset, side * height, mesh)) {
                return false;
            }
        }
    }
    return true;
}

}

/**
 * @brief Validate settings and assemble an indexed closed surface from planar contours.
 * @param outline Absolute curve commands in model units.
 * @param options Total depth and independent planar and rim sampling settings.
 * @return Complete mesh or no value if a stage cannot preserve the surface invariants.
 * @throws std::bad_alloc If the profile or output cannot be allocated.
 * @throws std::length_error If a buffer exceeds container capacity.
 */
std::optional<Mesh> Extrude(std::span<const Curve> outline, const Extrusion& options) {
    /*
     * The direct API and pipeline use identical validation and layer construction.
     */
    const auto profile = Detail::BuildProfile(outline, options);
    return profile ? Detail::BuildMesh(*profile, options) : std::nullopt;
}

/**
 * @brief Reuse the same oriented triangulation for flat and solid output.
 * @param profile Verified boundary and cap.
 * @param options Requested output mode, depth and rim.
 * @return Completed surface or no value when settings or geometry cannot be represented.
 * @throws std::bad_alloc If surface buffers cannot grow.
 * @throws std::length_error If output exceeds container capacity.
 */
std::optional<Mesh> Detail::BuildMesh(const Profile& profile, const Extrusion& options) {
    /*
     * A planar fill consists of a single positive-Z cap with its natural boundary.
     */
    Mesh mesh;
    mesh.corner_radius_ = profile.corner_radius_;
    if (!options.extrude_) {
        mesh.positions_.reserve(profile.points_.size());
        for (const auto point : profile.points_) {
            mesh.positions_.push_back({point.x_, point.y_, 0.0});
        }
        mesh.triangles_ = profile.triangles_;
        return mesh;
    }

    /*
     * Bound the rim sampling loop before any size arithmetic or trigonometry.
     */
    const double half = 0.5 * options.depth_;
    if (!(half > 0.0) || !std::isfinite(half) || options.radius_ < 0.0 ||
        !std::isfinite(options.radius_) || options.bevel_segments_ > 256) {
        return std::nullopt;
    }

    /*
     * Thin strokes can constrain horizontal travel without changing the requested
     * vertical rim depth or the ring heights. Reuse storage while reducing only
     * that travel. A straight sweep is the final fallback at grid resolution.
     */
    constexpr unsigned kMaxReductions = 12;
    const double       rimDepth       = std::min(half, options.radius_);
    double             insetLimit     = rimDepth;
    for (unsigned attempt = 0;; ++attempt) {
        /*
         * A shared equator replaces the straight wall at exactly half depth.
         */
        const double   radius   = insetLimit > 0.0 ? rimDepth : 0.0;
        const unsigned segments = RimSegments(radius, profile.tolerance_, options.bevel_segments_);
        const unsigned layers   = radius == 0.0 ? 2 : 2 * (segments + 1) - (radius == half);
        if (profile.points_.size() > std::numeric_limits<unsigned>::max() / layers) {
            return std::nullopt;
        }
        mesh.positions_.clear();
        mesh.triangles_.clear();
        mesh.positions_.reserve(layers * profile.points_.size());
        mesh.triangles_.reserve(
            2 * (profile.triangles_.size() + (layers - 1) * profile.points_.size()));

        /*
         * Both caps use existing seam vertices. Reverse only the lower cap.
         */
        const bool ready = radius > 0.0
                               ? RoundLayers(profile, half, radius, insetLimit, segments, mesh)
                               : AppendLayer(profile, {}, 0.0, -half, mesh) &&
                                     AppendLayer(profile, {}, 0.0, half, mesh);
        if (ready) {
            const auto top = static_cast<unsigned>(mesh.positions_.size() - profile.points_.size());
            for (const auto& [a, b, c] : profile.triangles_) {
                mesh.triangles_.push_back({c, b, a});
                mesh.triangles_.push_back({top + a, top + b, top + c});
            }
            if (IsValidSolid(mesh, half - radius)) {
                mesh.rim_depth_    = radius;
                mesh.rim_segments_ = segments;
                return mesh;
            }
        }
        if (radius == 0.0) {
            return std::nullopt;
        }
        insetLimit = attempt < kMaxReductions ? insetLimit * 0.5 : 0.0;
    }
}

}
