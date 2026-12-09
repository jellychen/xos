/**
 * @file revolution.cc
 * @brief Revolved profile and capsule meshes with continuous surface normals.
 */

#include "lathe.h"
#include "capsule.h"
#include "surface.h"

#include <glm/geometric.hpp>

#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Connect one band of a bottom-to-top surface of revolution.
 * @param indices Destination index buffer.
 * @param first First point on the lower ring.
 * @param stride Number of vertices per ring including the duplicate UV seam.
 * @param lowerPole Collapse the lower wedge edge at the axis.
 * @param upperPole Collapse the upper wedge edge at the axis.
 */
void AppendBand(
    std::vector<std::uint32_t>& indices,
    unsigned                    first,
    unsigned                    stride,
    bool                        lowerPole,
    bool                        upperPole) {
    for (unsigned point = 0; point + 1 < stride; ++point) {
        const auto a = first + point;
        const auto d = a + stride;
        // The second vertex shares the lower ring. At a pole that entire edge has zero length.
        if (!lowerPole) {
            indices.insert(indices.end(), {a, a + 1, d});
        }
        if (!upperPole) {
            indices.insert(indices.end(), {a + 1, d + 1, d});
        }
    }
}

/**
 * @brief Construct one ring from a position and normal in the meridian plane.
 * @param vertices Destination indexed vertex buffer.
 * @param profile Radius and Y height.
 * @param normal Outward radial and Y components of the normal.
 * @param segments Number of segments around Y.
 * @param start Initial angular phase.
 * @param length Angular sweep in radians.
 * @param v Top-down texture coordinate along the profile.
 * @param uOffset Half-wedge adjustment at a pole, or zero.
 */
void AppendMeridianRing(
    std::vector<Vertex>& vertices,
    glm::dvec2           profile,
    glm::dvec2           normal,
    unsigned             segments,
    double               start,
    double               length,
    double               v,
    double               uOffset = 0) {
    for (unsigned point = 0; point <= segments; ++point) {
        const auto angle  = Detail::SweepAngle(start, length, point, segments);
        const auto sine   = std::sin(angle);
        const auto cosine = std::cos(angle);
        vertices.push_back(
            {Detail::ToCoordinate({profile.x * sine, profile.y, profile.x * cosine}),
             Detail::Uv(double(point) / segments + uOffset, v),
             Detail::ToCoordinate({normal.x * sine, normal.y, normal.x * cosine})});
    }
}

}  // namespace

/**
 * @brief Sweep a user profile around Y and smooth the normals between profile segments.
 * @param profile Bottom-to-top radial and height coordinates.
 * @param segments Number of angular cells around Y.
 * @param start Initial angle from positive Z.
 * @param length Angular sweep in radians.
 * @return Indexed surface without end caps.
 */
static Geometry
BuildLathe(std::span<const Vec2> profile, unsigned segments, double start, double length) {
    Detail::ValidateSweep(start, length);
    if (profile.size() < 2 || segments < 3) {
        throw std::invalid_argument("A lathe needs two profile points and at least three segments");
    }
    std::vector<Vertex>        vertices;
    std::vector<std::uint32_t> indices;
    indices.reserve(Detail::CheckedElements(segments, profile.size() - 1, 6));
    const auto stride = segments + 1;
    vertices.reserve(Detail::CheckedElements(stride, profile.size()));

    // Keep unnormalized segment normals so a longer profile edge contributes proportionally.
    std::vector<glm::dvec2> differences;
    differences.reserve(profile.size() - 1);
    bool hasSurface = false;
    for (std::size_t row = 0; row < profile.size(); ++row) {
        const auto p = profile[row];
        if (p.x_ < 0 || !std::isfinite(p.x_) || !std::isfinite(p.y_)) {
            throw std::invalid_argument("Lathe coordinates require finite nonnegative radii");
        }
        if (row != 0) {
            const auto       previous = profile[row - 1];
            const glm::dvec2 delta{double(p.x_) - previous.x_, double(p.y_) - previous.y_};
            if (delta == glm::dvec2{}) {
                throw std::invalid_argument("Successive lathe points must be distinct");
            }
            hasSurface |= p.x_ > 0 || previous.x_ > 0;
            differences.push_back({delta.y, -delta.x});
        }
    }
    if (!hasSurface) {
        throw std::invalid_argument("The profile must extend beyond the axis");
    }

    for (std::size_t row = 0; row < profile.size(); ++row) {
        // At an endpoint only the adjacent segment is present. A cusp uses its outgoing normal.
        const auto previous = row == 0 ? glm::dvec2{} : differences[row - 1];
        const auto next     = row == differences.size() ? glm::dvec2{} : differences[row];
        const auto sum      = previous + next;
        const auto normal   = glm::normalize(sum == glm::dvec2{} ? next : sum);
        AppendMeridianRing(
            vertices,
            {profile[row].x_, profile[row].y_},
            normal,
            segments,
            start,
            length,
            1.0 - double(row) / double(profile.size() - 1));
        if (row != 0) {
            AppendBand(
                indices,
                static_cast<unsigned>((row - 1) * stride),
                stride,
                profile[row - 1].x_ == 0,
                profile[row].x_ == 0);
        }
    }
    return Geometry(std::move(vertices), std::move(indices));
}

/**
 * @brief Build the built-in spindle sample with the default tessellation.
 * @return Indexed lathe geometry with a three-point profile.
 */
static Geometry BuildLathe() {
    constexpr std::array<Vec2, 3> kProfile{
        {{0, -0.5f}, {0.5f, 0}, {0, 0.5f}}
    };
    return BuildLathe(kProfile, 12, 0, Detail::kTurn);
}

/**
 * @brief Create a capsule with arc-length mapping along the sides and hemispheres.
 * @param radius Common positive radius.
 * @param height Distance between the two sphere centers.
 * @param capSegments Number of subdivisions per hemisphere.
 * @param radialSegments Number of angular segments around the axis.
 * @param heightSegments Number of subdivisions on the straight section.
 * @return Indexed round mesh with continuous lighting across the seams.
 */
static Geometry BuildCapsule(
    float    radius,
    float    height,
    unsigned capSegments,
    unsigned radialSegments,
    unsigned heightSegments) {
    if (!Detail::Positive(radius) || !(height >= 0) || !std::isfinite(height) ||
        double(radius) + height * 0.5 > std::numeric_limits<float>::max() || capSegments == 0 ||
        radialSegments < 3 || heightSegments == 0) {
        throw std::invalid_argument("Capsule dimensions or segment counts are invalid");
    }
    // A zero-length straight section needs just one copy of the equator.
    const auto                 middle = height > 0 ? heightSegments : 0;
    const auto                 rows   = 2 * std::uint64_t{capSegments} + middle;
    std::vector<Vertex>        vertices;
    std::vector<std::uint32_t> indices;
    indices.reserve(Detail::CheckedElements(radialSegments, rows, 6));
    const auto stride = radialSegments + 1;
    vertices.reserve(Detail::CheckedElements(stride, rows + 1));
    constexpr double kQuarter      = std::numbers::pi / 2;
    const auto       capLength     = radius * kQuarter;
    const auto       profileLength = 2 * capLength + height;

    for (unsigned row = 0; row <= rows; ++row) {
        glm::dvec2 position;
        glm::dvec2 normal;
        double     distance = 0;
        if (row <= capSegments) {
            // The lower normal goes from axial to radial and joins the straight section exactly.
            const auto progress = double(row) / capSegments;
            const auto angle    = progress * kQuarter;
            normal              = {std::sin(angle), row == capSegments ? 0 : -std::cos(angle)};
            position            = {radius * normal.x, -0.5 * height + radius * normal.y};
            distance            = progress * capLength;
        } else if (row <= capSegments + middle) {
            const auto progress = double(row - capSegments) / middle;
            position            = {radius, (progress - 0.5) * height};
            normal              = {1, 0};
            distance            = capLength + progress * height;
        } else {
            // The upper normal returns to the axis at an exact pole.
            const auto progress = double(row - capSegments - middle) / capSegments;
            const auto angle    = progress * kQuarter;
            normal              = {row == rows ? 0 : std::cos(angle), std::sin(angle)};
            position            = {radius * normal.x, 0.5 * height + radius * normal.y};
            distance            = capLength + height + progress * capLength;
        }
        const auto uOffset = (row == 0 ? 0.5 : row == rows ? -0.5 : 0.0) / radialSegments;
        AppendMeridianRing(
            vertices,
            position,
            normal,
            radialSegments,
            -kQuarter,
            Detail::kTurn,
            1.0 - distance / profileLength,
            uOffset);
        if (row != 0) {
            AppendBand(indices, (row - 1) * stride, stride, row == 1, row == rows);
        }
    }
    return Geometry(std::move(vertices), std::move(indices));
}

/**
 * @brief Sweep a user profile around Y and smooth the normals between profile segments.
 * @param profile Bottom-to-top radial and height coordinates.
 * @param segments Number of angular cells around Y.
 * @param start Initial angle from positive Z.
 * @param length Angular sweep in radians.
 */
LatheGeometry::LatheGeometry(
    std::span<const Vec2> profile,
    unsigned              segments,
    double                start,
    double                length)
    : Geometry(BuildLathe(profile, segments, start, length)) {
}

/**
 * @brief Sweep a user profile around Y and smooth the normals between profile segments.
 * @param profile Bottom-to-top radial and height coordinates.
 * @param segments Number of angular cells around Y.
 * @param start Initial angle from positive Z.
 * @param length Angular sweep in radians.
 * @return Indexed surface without end caps.
 */
std::shared_ptr<const Geometry>
Geometry::Lathe(std::span<const Vec2> profile, unsigned segments, double start, double length) {
    return std::make_shared<const LatheGeometry>(profile, segments, start, length);
}

/**
 * @brief Build the built-in spindle sample with the default tessellation.
 */
LatheGeometry::LatheGeometry() : Geometry(BuildLathe()) {
}

/**
 * @brief Build the built-in spindle sample with the default tessellation.
 * @return Indexed lathe geometry with a three-point profile.
 */
std::shared_ptr<const Geometry> Geometry::Lathe() {
    return std::make_shared<const LatheGeometry>();
}

/**
 * @brief Create a capsule with arc-length mapping along the sides and hemispheres.
 * @param radius Common positive radius.
 * @param height Distance between the two sphere centers.
 * @param capSegments Number of subdivisions per hemisphere.
 * @param radialSegments Number of angular segments around the axis.
 * @param heightSegments Number of subdivisions on the straight section.
 */
CapsuleGeometry::CapsuleGeometry(
    float    radius,
    float    height,
    unsigned capSegments,
    unsigned radialSegments,
    unsigned heightSegments)
    : Geometry(BuildCapsule(radius, height, capSegments, radialSegments, heightSegments)) {
}

/**
 * @brief Create a capsule with arc-length mapping along the sides and hemispheres.
 * @param radius Common positive radius.
 * @param height Distance between the two sphere centers.
 * @param capSegments Number of subdivisions per hemisphere.
 * @param radialSegments Number of angular segments around the axis.
 * @param heightSegments Number of subdivisions on the straight section.
 * @return Indexed round mesh with continuous lighting across the seams.
 */
std::shared_ptr<const Geometry> Geometry::Capsule(
    float    radius,
    float    height,
    unsigned capSegments,
    unsigned radialSegments,
    unsigned heightSegments) {
    return std::make_shared<const CapsuleGeometry>(
        radius, height, capSegments, radialSegments, heightSegments);
}

}  // namespace XOS::Nerion
