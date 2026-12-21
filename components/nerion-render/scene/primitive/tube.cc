/**
 * @file tube.cc
 * @brief Round path sweep with stable longitudinal UVs and smooth cross-section normals.
 */

#include "tube.h"
#include "surface.h"
#include "sweep-frame.h"

#include <utility>

namespace XOS::Nerion {

/**
 * @brief Create a tube from circular sections perpendicular to a centerline.
 * @param path Callback evaluating a point at normalized arc length.
 * @param tubularSegments Number of longitudinal cells.
 * @param radius Positive radius of the circular cross section.
 * @param radialSegments Number of angular cells per section.
 * @param closed Whether to close the tube along the centerline.
 * @return Shareable triangle geometry for the swept surface.
 */
static Geometry BuildTube(
    const std::function<Vec3(double)>& path,
    unsigned                           tubularSegments,
    float                              radius,
    unsigned                           radialSegments,
    bool                               closed) {
    if (!Detail::Positive(radius) || radialSegments < 3) {
        throw std::invalid_argument("Tube radius and radial segments must be positive");
    }
    std::vector<Vertex>        vertices;
    std::vector<std::uint32_t> indices;
    indices.reserve(Detail::CheckedElements(tubularSegments, radialSegments, 6));
    const auto stride = radialSegments + 1;
    vertices.reserve(Detail::CheckedElements(stride, std::uint64_t{tubularSegments} + 1));
    const auto frames = Detail::BuildSweepFrames(path, tubularSegments, closed);
    for (unsigned row = 0; row <= tubularSegments; ++row) {
        const auto& frame = frames[row];
        // Duplicate both UV seam endpoints even when their positions coincide.
        for (unsigned point = 0; point <= radialSegments; ++point) {
            const auto angle = Detail::SweepAngle(0, Detail::kTurn, point, radialSegments);
            const auto normal =
                -std::cos(angle) * frame.normal_ + std::sin(angle) * frame.binormal_;
            vertices.push_back(
                {Detail::ToCoordinate(frame.center_ + double(radius) * normal),
                 Detail::Uv(double(row) / tubularSegments, 1.0 - double(point) / radialSegments),
                 Detail::ToCoordinate(normal)});
        }
    }
    for (unsigned row = 0; row < tubularSegments; ++row) {
        for (unsigned point = 0; point < radialSegments; ++point) {
            const auto a = row * stride + point;
            const auto b = a + stride;
            indices.insert(indices.end(), {a, b, a + 1, b, b + 1, a + 1});
        }
    }
    return Geometry(std::move(vertices), std::move(indices));
}

/**
 * @brief Sweep the built-in quadratic Bézier path with uniform arc-length samples.
 * @return Default tube geometry.
 */
static Geometry BuildTube() {
    // This curve has speed 4 sqrt(t² + (1 - t)²). Use its analytic length and
    // invert it by bisection so the longitudinal UVs are evenly distributed.
    const auto lengthAt = [](double t) {
        const auto x = 2 * t - 1;
        return x * std::hypot(x, 1.0) + std::asinh(x);
    };
    const auto length = lengthAt(1);
    return BuildTube(
        [&](double u) {
            const auto target = (2 * u - 1) * length;
            double     low    = 0;
            double     high   = 1;
            for (unsigned iteration = 0; iteration < 32; ++iteration) {
                const auto middle = (low + high) * 0.5;
                if (lengthAt(middle) < target) {
                    low = middle;
                } else {
                    high = middle;
                }
            }
            const auto t = u == 0 || u == 1 ? u : (low + high) * 0.5;
            return Detail::ToCoordinate({-1 + 2 * t * t, 1 - 2 * (1 - t) * (1 - t), 0});
        },
        64,
        1,
        8,
        false);
}

/**
 * @brief Create a tube from circular sections perpendicular to a centerline.
 * @param path Callback evaluating a point at normalized arc length.
 * @param tubularSegments Number of longitudinal cells.
 * @param radius Positive radius of the circular cross section.
 * @param radialSegments Number of angular cells per section.
 * @param closed Whether to close the tube along the centerline.
 */
TubeGeometry::TubeGeometry(
    const std::function<Vec3(double)>& path,
    unsigned                           tubularSegments,
    float                              radius,
    unsigned                           radialSegments,
    bool                               closed)
    : Geometry(BuildTube(path, tubularSegments, radius, radialSegments, closed)) {
}

/**
 * @brief Create a tube from circular sections perpendicular to a centerline.
 * @param path Callback evaluating a point at normalized arc length.
 * @param tubularSegments Number of longitudinal cells.
 * @param radius Positive radius of the circular cross section.
 * @param radialSegments Number of angular cells per section.
 * @param closed Whether to close the tube along the centerline.
 * @return Shareable triangle geometry for the swept surface.
 */
std::shared_ptr<const Geometry> Geometry::Tube(
    const std::function<Vec3(double)>& path,
    unsigned                           tubularSegments,
    float                              radius,
    unsigned                           radialSegments,
    bool                               closed) {
    return std::make_shared<const TubeGeometry>(
        path, tubularSegments, radius, radialSegments, closed);
}

/**
 * @brief Sweep the built-in quadratic Bézier path with uniform arc-length samples.
 */
TubeGeometry::TubeGeometry() : Geometry(BuildTube()) {
}

/**
 * @brief Sweep the built-in quadratic Bézier path with uniform arc-length samples.
 * @return Default tube geometry.
 */
std::shared_ptr<const Geometry> Geometry::Tube() {
    return std::make_shared<const TubeGeometry>();
}

}  // namespace XOS::Nerion
