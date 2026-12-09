/**
 * @file polyhedron.cc
 * @brief General spherical subdivision and the four built-in Platonic solid presets.
 */

#include "polyhedron.h"
#include "tetrahedron.h"
#include "octahedron.h"
#include "icosahedron.h"
#include "dodecahedron.h"
#include "surface.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Project a subdivided point onto the sphere.
 * @param point Nonzero local point of the source polyhedron.
 * @return Unit direction toward the projected point.
 */
[[nodiscard]] glm::dvec3 Project(const glm::dvec3& point) {
    const auto length = glm::length(point);
    if (!Detail::Positive(length)) {
        throw std::invalid_argument("Polyhedron points must project to a finite sphere");
    }
    return point / length;
}

/**
 * @brief Emit a projected triangle with its own longitudinal UV seam.
 * @param output Destination expanded triangle buffer.
 * @param directions Unit vectors in the face's winding order.
 * @param radius Radius applied to the directions.
 * @param smooth Use radial normals for subdivided faces.
 */
void AppendTriangle(
    std::vector<Vertex>&             output,
    const std::array<glm::dvec3, 3>& directions,
    double                           radius,
    bool                             smooth) {
    const auto cross = glm::cross(directions[1] - directions[0], directions[2] - directions[0]);
    // A collapsed face cannot produce a surface normal or a useful UV triangle.
    if (glm::dot(cross, cross) == 0) {
        throw std::invalid_argument("Projected polyhedron triangles must have positive area");
    }
    const auto            faceNormal    = glm::normalize(cross);
    const auto            center        = directions[0] + directions[1] + directions[2];
    const auto            centerAzimuth = std::atan2(center.z, -center.x);
    std::array<double, 3> u{};
    for (std::size_t i = 0; i < u.size(); ++i) {
        const auto& p = directions[i];
        // A pole inherits the face's azimuth because its own longitude is undefined.
        const auto azimuth = p.x == 0 && p.z == 0 ? centerAzimuth : std::atan2(p.z, -p.x);
        u[i]               = 0.5 + azimuth / Detail::kTurn;
        if (u[i] == 1 && centerAzimuth < 0) {
            u[i] = 0;
        }
    }
    const auto [minimum, maximum] = std::ranges::minmax(u);
    const bool straddlesSeam      = maximum > 0.9 && minimum < 0.1;
    for (std::size_t i = 0; i < u.size(); ++i) {
        const auto& p = directions[i];
        // UVs are top-down. Permit U above one across the seam for repeating textures.
        const auto v = 0.5 + std::atan2(-p.y, std::hypot(p.x, p.z)) / std::numbers::pi;
        output.push_back(
            {Detail::ToCoordinate(radius * p),
             Detail::Uv(u[i] + (straddlesSeam && u[i] < 0.2 ? 1.0 : 0.0), v),
             Detail::ToCoordinate(smooth ? p : faceNormal)});
    }
}

}  // namespace

/**
 * @brief Subdivide each input face in barycentric space and project onto a sphere.
 * @param vertices Source corners relative to the origin.
 * @param indices Triangulated faces with outward winding.
 * @param radius Positive radius of the output.
 * @param detail Additional segments per edge beyond the original single segment.
 * @return Expanded triangles with separate UVs for each seam-crossing face.
 */
static Geometry BuildPolyhedron(
    std::span<const Vec3>          vertices,
    std::span<const std::uint32_t> indices,
    float                          radius,
    unsigned                       detail) {
    if (!Detail::Positive(radius) || indices.empty() || indices.size() % 3 != 0 ||
        std::ranges::any_of(indices, [&](auto index) { return index >= vertices.size(); })) {
        throw std::invalid_argument(
            "A polyhedron needs valid triangle indices and a positive radius");
    }
    const auto          divisions = std::uint64_t{detail} + 1;
    const auto          cells     = Detail::CheckedElements(divisions, divisions);
    std::vector<Vertex> output;
    output.reserve(Detail::CheckedElements(indices.size(), cells));

    for (std::size_t face = 0; face < indices.size(); face += 3) {
        const auto a      = Detail::ToDouble(vertices[indices[face]]);
        const auto b      = Detail::ToDouble(vertices[indices[face + 1]]);
        const auto c      = Detail::ToDouble(vertices[indices[face + 2]]);
        const auto sample = [&](unsigned i, unsigned j) {
            // Use symmetric weights so shared edges project identically in opposite winding.
            return Project(
                (double(divisions - i - j) * a + double(i) * b + double(j) * c) /
                double(divisions));
        };
        for (unsigned row = 0; row < divisions; ++row) {
            for (unsigned column = 0; column + row < divisions; ++column) {
                const auto p = sample(column, row);
                const auto q = sample(column + 1, row);
                const auto r = sample(column, row + 1);
                AppendTriangle(output, {p, q, r}, radius, detail != 0);
                // The final cell in each row consists of a single boundary triangle.
                if (column + row + 1 < divisions) {
                    AppendTriangle(
                        output, {q, sample(column + 1, row + 1), r}, radius, detail != 0);
                }
            }
        }
    }
    return Geometry(std::move(output));
}

/**
 * @brief Project the four corners of the tetrahedron through the shared subdivision path.
 * @param radius Positive vertex radius.
 * @param detail Additional projected segments per edge.
 * @return Tetrahedral geometry.
 */
static Geometry BuildTetrahedron(float radius, unsigned detail) {
    constexpr std::array<Vec3, 4> kCorners{
        {{1, 1, 1}, {-1, -1, 1}, {-1, 1, -1}, {1, -1, -1}}
    };
    constexpr std::array<std::uint32_t, 12> kTriangles{2, 1, 0, 0, 3, 2, 1, 3, 0, 2, 3, 1};
    return BuildPolyhedron(kCorners, kTriangles, radius, detail);
}

/**
 * @brief Project the six coordinate directions into an octahedron.
 * @param radius Positive vertex radius.
 * @param detail Additional projected segments per edge.
 * @return Octahedral geometry.
 */
static Geometry BuildOctahedron(float radius, unsigned detail) {
    constexpr std::array<Vec3, 6> kCorners{
        {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}
    };
    constexpr std::array<std::uint32_t, 24> kTriangles{0, 2, 4, 0, 4, 3, 0, 3, 5, 0, 5, 2,
                                                       1, 2, 5, 1, 5, 3, 1, 3, 4, 1, 4, 2};
    return BuildPolyhedron(kCorners, kTriangles, radius, detail);
}

/**
 * @brief Project the golden-ratio corners of an icosahedron.
 * @param radius Positive vertex radius.
 * @param detail Additional projected segments per edge.
 * @return Icosahedral geometry.
 */
static Geometry BuildIcosahedron(float radius, unsigned detail) {
    constexpr float                kPhi = std::numbers::phi_v<float>;
    constexpr std::array<Vec3, 12> kCorners{
        {{-1, kPhi, 0},
         {1, kPhi, 0},
         {-1, -kPhi, 0},
         {1, -kPhi, 0},
         {0, -1, kPhi},
         {0, 1, kPhi},
         {0, -1, -kPhi},
         {0, 1, -kPhi},
         {kPhi, 0, -1},
         {kPhi, 0, 1},
         {-kPhi, 0, -1},
         {-kPhi, 0, 1}}
    };
    constexpr std::array<std::uint32_t, 60> kTriangles{
        0, 11, 5,  0, 5,  1, 0, 1, 7, 0, 7,  10, 0, 10, 11, 1, 5, 9, 5, 11,
        4, 11, 10, 2, 10, 7, 6, 7, 1, 8, 3,  9,  4, 3,  4,  2, 3, 2, 6, 3,
        6, 8,  3,  8, 9,  4, 9, 5, 2, 4, 11, 6,  2, 10, 8,  6, 7, 9, 8, 1};
    return BuildPolyhedron(kCorners, kTriangles, radius, detail);
}

/**
 * @brief Project the twenty corners of a dodecahedron with triangulated pentagons.
 * @param radius Positive vertex radius.
 * @param detail Additional projected segments per triangular edge.
 * @return Dodecahedral geometry.
 */
static Geometry BuildDodecahedron(float radius, unsigned detail) {
    constexpr float                kPhi        = std::numbers::phi_v<float>;
    constexpr float                kReciprocal = 1 / kPhi;
    constexpr std::array<Vec3, 20> kCorners{
        {{-1, -1, -1},
         {-1, -1, 1},
         {-1, 1, -1},
         {-1, 1, 1},
         {1, -1, -1},
         {1, -1, 1},
         {1, 1, -1},
         {1, 1, 1},
         {0, -kReciprocal, -kPhi},
         {0, -kReciprocal, kPhi},
         {0, kReciprocal, -kPhi},
         {0, kReciprocal, kPhi},
         {-kReciprocal, -kPhi, 0},
         {-kReciprocal, kPhi, 0},
         {kReciprocal, -kPhi, 0},
         {kReciprocal, kPhi, 0},
         {-kPhi, 0, -kReciprocal},
         {kPhi, 0, -kReciprocal},
         {-kPhi, 0, kReciprocal},
         {kPhi, 0, kReciprocal}}
    };
    constexpr std::array<std::uint32_t, 108> kTriangles{
        3,  11, 7,  3,  7,  15, 3,  15, 13, 7,  19, 17, 7,  17, 6,  7,  6, 15, 17, 4,  8,  17,
        8,  10, 17, 10, 6,  8,  0,  16, 8,  16, 2,  8,  2,  10, 0,  12, 1, 0,  1,  18, 0,  18,
        16, 6,  10, 2,  6,  2,  13, 6,  13, 15, 2,  16, 18, 2,  18, 3,  2, 3,  13, 18, 1,  9,
        18, 9,  11, 18, 11, 3,  4,  14, 12, 4,  12, 0,  4,  0,  8,  11, 9, 5,  11, 5,  19, 11,
        19, 7,  19, 5,  14, 19, 14, 4,  19, 4,  17, 1,  12, 14, 1,  14, 5, 1,  5,  9};
    return BuildPolyhedron(kCorners, kTriangles, radius, detail);
}

/**
 * @brief Subdivide each input face in barycentric space and project onto a sphere.
 * @param vertices Source corners relative to the origin.
 * @param indices Triangulated faces with outward winding.
 * @param radius Positive radius of the output.
 * @param detail Additional segments per edge beyond the original single segment.
 */
PolyhedronGeometry::PolyhedronGeometry(
    std::span<const Vec3>          vertices,
    std::span<const std::uint32_t> indices,
    float                          radius,
    unsigned                       detail)
    : Geometry(BuildPolyhedron(vertices, indices, radius, detail)) {
}

/**
 * @brief Subdivide each input face in barycentric space and project onto a sphere.
 * @param vertices Source corners relative to the origin.
 * @param indices Triangulated faces with outward winding.
 * @param radius Positive radius of the output.
 * @param detail Additional segments per edge beyond the original single segment.
 * @return Expanded triangles with separate UVs for each seam-crossing face.
 */
std::shared_ptr<const Geometry> Geometry::Polyhedron(
    std::span<const Vec3>          vertices,
    std::span<const std::uint32_t> indices,
    float                          radius,
    unsigned                       detail) {
    return std::make_shared<const PolyhedronGeometry>(vertices, indices, radius, detail);
}

/**
 * @brief Project the four corners of the tetrahedron through the shared subdivision path.
 * @param radius Positive vertex radius.
 * @param detail Additional projected segments per edge.
 */
TetrahedronGeometry::TetrahedronGeometry(float radius, unsigned detail)
    : Geometry(BuildTetrahedron(radius, detail)) {
}

/**
 * @brief Project the four corners of the tetrahedron through the shared subdivision path.
 * @param radius Positive vertex radius.
 * @param detail Additional projected segments per edge.
 * @return Tetrahedral geometry.
 */
std::shared_ptr<const Geometry> Geometry::Tetrahedron(float radius, unsigned detail) {
    return std::make_shared<const TetrahedronGeometry>(radius, detail);
}

/**
 * @brief Project the six coordinate directions into an octahedron.
 * @param radius Positive vertex radius.
 * @param detail Additional projected segments per edge.
 */
OctahedronGeometry::OctahedronGeometry(float radius, unsigned detail)
    : Geometry(BuildOctahedron(radius, detail)) {
}

/**
 * @brief Project the six coordinate directions into an octahedron.
 * @param radius Positive vertex radius.
 * @param detail Additional projected segments per edge.
 * @return Octahedral geometry.
 */
std::shared_ptr<const Geometry> Geometry::Octahedron(float radius, unsigned detail) {
    return std::make_shared<const OctahedronGeometry>(radius, detail);
}

/**
 * @brief Project the golden-ratio corners of an icosahedron.
 * @param radius Positive vertex radius.
 * @param detail Additional projected segments per edge.
 */
IcosahedronGeometry::IcosahedronGeometry(float radius, unsigned detail)
    : Geometry(BuildIcosahedron(radius, detail)) {
}

/**
 * @brief Project the golden-ratio corners of an icosahedron.
 * @param radius Positive vertex radius.
 * @param detail Additional projected segments per edge.
 * @return Icosahedral geometry.
 */
std::shared_ptr<const Geometry> Geometry::Icosahedron(float radius, unsigned detail) {
    return std::make_shared<const IcosahedronGeometry>(radius, detail);
}

/**
 * @brief Project the twenty corners of a dodecahedron with triangulated pentagons.
 * @param radius Positive vertex radius.
 * @param detail Additional projected segments per triangular edge.
 */
DodecahedronGeometry::DodecahedronGeometry(float radius, unsigned detail)
    : Geometry(BuildDodecahedron(radius, detail)) {
}

/**
 * @brief Project the twenty corners of a dodecahedron with triangulated pentagons.
 * @param radius Positive vertex radius.
 * @param detail Additional projected segments per triangular edge.
 * @return Dodecahedral geometry.
 */
std::shared_ptr<const Geometry> Geometry::Dodecahedron(float radius, unsigned detail) {
    return std::make_shared<const DodecahedronGeometry>(radius, detail);
}

}  // namespace XOS::Nerion
