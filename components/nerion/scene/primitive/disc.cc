/**
 * @file disc.cc
 * @brief Indexed flat sectors with radius-relative planar texture coordinates.
 */

#include "circle.h"
#include "ring.h"
#include "surface.h"

#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Append a +Z-facing point on a planar arc.
 * @param vertices Destination vertex array.
 * @param radius Distance from the origin.
 * @param angle Azimuth from positive X.
 * @param outerRadius Radius used to map the disc into a unit UV square.
 */
void AppendDiscPoint(
    std::vector<Vertex>& vertices,
    double               radius,
    double               angle,
    double               outerRadius) {
    const auto x = radius * std::cos(angle);
    const auto y = radius * std::sin(angle);
    vertices.push_back({
        {static_cast<float>(x), static_cast<float>(y), 0},
        Detail::Uv(0.5 + x / (2 * outerRadius), 0.5 - y / (2 * outerRadius)),
        {                    0,                     0, 1}
    });
}

}  // namespace

/**
 * @brief Create a circle or circular sector as an indexed triangle fan.
 * @param radius Positive distance from the center to the perimeter.
 * @param segments Number of angular wedges.
 * @param start First perimeter angle.
 * @param length Positive counterclockwise sweep.
 * @return Flat +Z-facing geometry with planar UVs.
 */
static Geometry BuildCircle(float radius, unsigned segments, double start, double length) {
    Detail::ValidateSweep(start, length);
    if (!Detail::Positive(radius) || segments < 3) {
        throw std::invalid_argument("Circle needs a positive radius and at least three segments");
    }
    std::vector<Vertex>        vertices;
    std::vector<std::uint32_t> indices;
    indices.reserve(Detail::CheckedElements(segments, 1, 3));
    vertices.reserve(static_cast<std::size_t>(segments) + 2);
    AppendDiscPoint(vertices, 0, start, radius);
    // A single center vertex is sufficient because both UV components are planar.
    for (unsigned point = 0; point <= segments; ++point) {
        AppendDiscPoint(
            vertices, radius, Detail::SweepAngle(start, length, point, segments), radius);
    }
    for (unsigned wedge = 0; wedge < segments; ++wedge) {
        indices.insert(indices.end(), {wedge + 1, wedge + 2, 0});
    }
    return Geometry(std::move(vertices), std::move(indices));
}

/**
 * @brief Tessellate a ring into radial bands and angular wedges.
 * @param innerRadius Radius of the hole, or zero for a filled center.
 * @param outerRadius Positive outer radius.
 * @param thetaSegments Number of angular wedges.
 * @param phiSegments Number of radial bands.
 * @param start First angle in radians.
 * @param length Counterclockwise angular sweep.
 * @return Flat geometry with UVs mapped relative to the outer radius.
 */
static Geometry BuildRing(
    float    innerRadius,
    float    outerRadius,
    unsigned thetaSegments,
    unsigned phiSegments,
    double   start,
    double   length) {
    Detail::ValidateSweep(start, length);
    if (!(innerRadius >= 0 && innerRadius < outerRadius) || !Detail::Positive(outerRadius) ||
        thetaSegments < 3 || phiSegments == 0) {
        throw std::invalid_argument("Ring radii or segment counts are invalid");
    }
    std::vector<Vertex>        vertices;
    std::vector<std::uint32_t> indices;
    indices.reserve(Detail::CheckedElements(thetaSegments, phiSegments, 6));
    const auto stride = thetaSegments + 1;
    vertices.reserve(Detail::CheckedElements(stride, std::uint64_t{phiSegments} + 1));
    // Each radial band uses the same angles and a linearly interpolated radius.
    for (unsigned row = 0; row <= phiSegments; ++row) {
        const double r =
            std::lerp(double(innerRadius), double(outerRadius), double(row) / phiSegments);
        for (unsigned point = 0; point <= thetaSegments; ++point) {
            AppendDiscPoint(
                vertices, r, Detail::SweepAngle(start, length, point, thetaSegments), outerRadius);
        }
    }
    for (unsigned row = 0; row < phiSegments; ++row) {
        for (unsigned point = 0; point < thetaSegments; ++point) {
            const auto a = row * stride + point;
            const auto b = a + stride;
            // At a zero-radius inner ring the two inner endpoints collapse to one point.
            if (row != 0 || innerRadius != 0) {
                indices.insert(indices.end(), {a, b, a + 1});
            }
            indices.insert(indices.end(), {b, b + 1, a + 1});
        }
    }
    return Geometry(std::move(vertices), std::move(indices));
}

/**
 * @brief Create a circle or circular sector as an indexed triangle fan.
 * @param radius Positive distance from the center to the perimeter.
 * @param segments Number of angular wedges.
 * @param start First perimeter angle.
 * @param length Positive counterclockwise sweep.
 */
CircleGeometry::CircleGeometry(float radius, unsigned segments, double start, double length)
    : Geometry(BuildCircle(radius, segments, start, length)) {
}

/**
 * @brief Create a circle or circular sector as an indexed triangle fan.
 * @param radius Positive distance from the center to the perimeter.
 * @param segments Number of angular wedges.
 * @param start First perimeter angle.
 * @param length Positive counterclockwise sweep.
 * @return Flat +Z-facing geometry with planar UVs.
 */
std::shared_ptr<const Geometry>
Geometry::Circle(float radius, unsigned segments, double start, double length) {
    return std::make_shared<const CircleGeometry>(radius, segments, start, length);
}

/**
 * @brief Tessellate a ring into radial bands and angular wedges.
 * @param innerRadius Radius of the hole, or zero for a filled center.
 * @param outerRadius Positive outer radius.
 * @param thetaSegments Number of angular wedges.
 * @param phiSegments Number of radial bands.
 * @param start First angle in radians.
 * @param length Counterclockwise angular sweep.
 */
RingGeometry::RingGeometry(
    float    innerRadius,
    float    outerRadius,
    unsigned thetaSegments,
    unsigned phiSegments,
    double   start,
    double   length)
    : Geometry(BuildRing(innerRadius, outerRadius, thetaSegments, phiSegments, start, length)) {
}

/**
 * @brief Tessellate a ring into radial bands and angular wedges.
 * @param innerRadius Radius of the hole, or zero for a filled center.
 * @param outerRadius Positive outer radius.
 * @param thetaSegments Number of angular wedges.
 * @param phiSegments Number of radial bands.
 * @param start First angle in radians.
 * @param length Counterclockwise angular sweep.
 * @return Flat geometry with UVs mapped relative to the outer radius.
 */
std::shared_ptr<const Geometry> Geometry::Ring(
    float    innerRadius,
    float    outerRadius,
    unsigned thetaSegments,
    unsigned phiSegments,
    double   start,
    double   length) {
    return std::make_shared<const RingGeometry>(
        innerRadius, outerRadius, thetaSegments, phiSegments, start, length);
}

}  // namespace XOS::Nerion
