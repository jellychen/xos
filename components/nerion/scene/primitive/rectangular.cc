/**
 * @file rectangular.cc
 * @brief Indexed planar grids and the six independently textured faces of a subdivided box.
 */

#include "plane.h"
#include "box.h"
#include "surface.h"

#include <glm/geometric.hpp>

#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Append a counterclockwise rectangle split into an indexed UV grid.
 * @param vertices Destination attributes shared within the face.
 * @param indices Destination triangle connectivity.
 * @param center Rectangle center in local space.
 * @param right Whole width vector from left to right.
 * @param down Whole height vector from top to bottom.
 * @param columns Number of horizontal cells.
 * @param rows Number of vertical cells.
 */
void AppendGrid(
    std::vector<Vertex>&        vertices,
    std::vector<std::uint32_t>& indices,
    glm::dvec3                  center,
    glm::dvec3                  right,
    glm::dvec3                  down,
    unsigned                    columns,
    unsigned                    rows) {
    // The texture grid grows right and down, so down × right is the outward direction.
    const auto normal = Detail::ToCoordinate(glm::normalize(glm::cross(down, right)));
    const auto first  = static_cast<std::uint32_t>(vertices.size());
    const auto stride = columns + 1;
    for (unsigned y = 0; y <= rows; ++y) {
        // Duplicate the face boundary so every face owns an independent UV rectangle.
        const auto v = static_cast<double>(y) / rows;
        for (unsigned x = 0; x <= columns; ++x) {
            const auto u = static_cast<double>(x) / columns;
            const auto p = center + (u - 0.5) * right + (v - 0.5) * down;
            vertices.push_back({Detail::ToCoordinate(p), Detail::Uv(u, v), normal});
        }
    }
    // Each cell has a diagonal from bottom left to top right, as in the reference grid.
    for (unsigned y = 0; y < rows; ++y) {
        for (unsigned x = 0; x < columns; ++x) {
            const auto a = first + y * stride + x;
            const auto d = a + stride;
            indices.insert(indices.end(), {a, d, a + 1, d, d + 1, a + 1});
        }
    }
}

}  // namespace

/**
 * @brief Create an indexed rectilinear grid in the local XY plane.
 * @param width Full width along X.
 * @param height Full height along Y.
 * @param widthSegments Horizontal cell count.
 * @param heightSegments Vertical cell count.
 * @return Shareable triangle geometry.
 */
static Geometry
BuildPlane(float width, float height, unsigned widthSegments, unsigned heightSegments) {
    if (!Detail::Positive(width) || !Detail::Positive(height) || widthSegments == 0 ||
        heightSegments == 0) {
        throw std::invalid_argument("A plane needs positive dimensions and subdivisions");
    }
    std::vector<Vertex>        vertices;
    std::vector<std::uint32_t> indices;
    indices.reserve(Detail::CheckedElements(widthSegments, heightSegments, 6));
    vertices.reserve(
        Detail::CheckedElements(
            std::uint64_t{widthSegments} + 1, std::uint64_t{heightSegments} + 1));
    AppendGrid(
        vertices, indices, {}, {width, 0, 0}, {0, -height, 0}, widthSegments, heightSegments);
    return Geometry(std::move(vertices), std::move(indices));
}

/**
 * @brief Build an indexed box with independently tessellated faces.
 * @param width Full extent along X.
 * @param height Full extent along Y.
 * @param depth Full extent along Z.
 * @param widthSegments Number of subdivisions along X.
 * @param heightSegments Number of subdivisions along Y.
 * @param depthSegments Number of subdivisions along Z.
 * @return Six grouped faces in +X, -X, +Y, -Y, +Z, -Z material order.
 */
static Geometry BuildBox(
    float    width,
    float    height,
    float    depth,
    unsigned widthSegments,
    unsigned heightSegments,
    unsigned depthSegments) {
    if (!Detail::Positive(width) || !Detail::Positive(height) || !Detail::Positive(depth) ||
        widthSegments == 0 || heightSegments == 0 || depthSegments == 0) {
        throw std::invalid_argument("A box needs positive dimensions and subdivisions");
    }

    // Accumulate the three pairs of opposite faces before creating the arrays.
    const auto                 xy    = Detail::CheckedElements(widthSegments, heightSegments, 12);
    const auto                 xz    = Detail::CheckedElements(widthSegments, depthSegments, 12);
    const auto                 zy    = Detail::CheckedElements(depthSegments, heightSegments, 12);
    const auto                 total = Detail::CheckedElements(std::uint64_t{xy} + xz + zy, 1);
    std::vector<Vertex>        vertices;
    std::vector<std::uint32_t> indices;
    indices.reserve(total);
    std::array<std::uint32_t, 7> starts{};
    unsigned                     face = 0;
    const auto                   append =
        [&](glm::dvec3 center, glm::dvec3 right, glm::dvec3 down, unsigned columns, unsigned rows) {
            AppendGrid(vertices, indices, center, right, down, columns, rows);
            starts[++face] = static_cast<std::uint32_t>(indices.size());
        };
    append({0.5 * width, 0, 0}, {0, 0, -depth}, {0, -height, 0}, depthSegments, heightSegments);
    append({-0.5 * width, 0, 0}, {0, 0, depth}, {0, -height, 0}, depthSegments, heightSegments);
    append({0, 0.5 * height, 0}, {width, 0, 0}, {0, 0, depth}, widthSegments, depthSegments);
    append({0, -0.5 * height, 0}, {width, 0, 0}, {0, 0, -depth}, widthSegments, depthSegments);
    append({0, 0, 0.5 * depth}, {width, 0, 0}, {0, -height, 0}, widthSegments, heightSegments);
    append({0, 0, -0.5 * depth}, {-width, 0, 0}, {0, -height, 0}, widthSegments, heightSegments);

    auto result = Geometry(std::move(vertices), std::move(indices));
    // One material slot per face regardless of how the sides were subdivided.
    for (std::uint32_t slot = 0; slot < face; ++slot) {
        result.AddGroup(starts[slot], starts[slot + 1] - starts[slot], slot);
    }
    return result;
}

/**
 * @brief Build an axis-aligned box with independent UVs for each face.
 * @param width Width of the affected image or rendering region.
 * @param depth Depth attachment or depth data consumed by the operation.
 * @param height Box height in local units.
 * @return Owned geometry for a box with the requested dimensions.
 */
static Geometry BuildBox(float width, float height, float depth) {
    if (!(width > 0 && height > 0 && depth > 0) || !std::isfinite(width) ||
        !std::isfinite(height) || !std::isfinite(depth)) {
        throw std::invalid_argument("Box dimensions must be finite and positive");
    }

    // Half width from the origin to the side faces.
    const float x = width / 2;
    // Half height from the origin to the top and bottom faces.
    const float y = height / 2;
    // Half depth from the origin to the front and back faces.
    const float z = depth / 2;
    // Positions reused by adjacent faces.
    const std::array<Vec3, 8> corners{
        {
         {-x, -y, -z},
         {x, -y, -z},
         {x, y, -z},
         {-x, y, -z},
         {-x, -y, z},
         {x, -y, z},
         {x, y, z},
         {-x, y, z},
         }
    };
    // Four perimeter vertices per face in consistent winding order.
    constexpr std::array<std::array<int, 4>, 6> faces{
        {
         {4, 5, 6, 7},
         {1, 0, 3, 2},
         {0, 4, 7, 3},
         {5, 1, 2, 6},
         {7, 6, 2, 3},
         {0, 1, 5, 4},
         }
    };
    // Top-to-bottom UV coordinates for one face.
    constexpr std::array<Vec2, 4> uv{
        {{0, 1}, {1, 1}, {1, 0}, {0, 0}}
    };
    // Two triangles covering each face.
    constexpr std::array<int, 6> indices{0, 1, 2, 0, 2, 3};
    // Outward unit normals in the same order as the six faces.
    constexpr std::array<Vec3, 6> normals{
        {{0, 0, 1}, {0, 0, -1}, {-1, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, -1, 0}}
    };

    // Expanded triangle list with independent face UVs.
    std::vector<Vertex> vertices;
    vertices.reserve(36);
    for (std::size_t face = 0; face < faces.size(); ++face) {
        for (int index : indices) {
            vertices.push_back({corners[faces[face][index]], uv[index], normals[face], {}, 0});
        }
    }
    // Keep the existing vertex order and expose Three.js slots in +X, -X, +Y, -Y, +Z, -Z order.
    auto                                   box = Geometry(std::move(vertices));
    constexpr std::array<std::uint32_t, 6> faceBySlot{3, 2, 4, 5, 0, 1};
    for (std::uint32_t slot = 0; slot < faceBySlot.size(); ++slot) {
        box.AddGroup(faceBySlot[slot] * indices.size(), indices.size(), slot);
    }
    return box;
}

/**
 * @brief Create an indexed rectangle in the XY plane with +Z-facing winding.
 * @param width Full extent along X in local units.
 * @param height Full extent along Y in local units.
 * @return Two counterclockwise triangles with top-down UVs.
 */
static Geometry BuildPlane(float width, float height) {
    if (!(width > 0 && height > 0) || !std::isfinite(width) || !std::isfinite(height)) {
        throw std::invalid_argument("Plane dimensions must be finite and positive");
    }
    const float    x = width * 0.5f;
    const float    y = height * 0.5f;
    constexpr Vec3 normal{0, 0, 1};
    return Geometry(
        std::vector<Vertex>{
            {{-x, -y, 0}, {0, 1}, normal},
            { {x, -y, 0}, {1, 1}, normal},
            {  {x, y, 0}, {1, 0}, normal},
            { {-x, y, 0}, {0, 0}, normal}
    },
        std::vector<std::uint32_t>{0, 1, 2, 0, 2, 3});
}

/**
 * @brief Create an indexed rectilinear grid in the local XY plane.
 * @param width Full width along X.
 * @param height Full height along Y.
 * @param widthSegments Horizontal cell count.
 * @param heightSegments Vertical cell count.
 */
PlaneGeometry::PlaneGeometry(
    float    width,
    float    height,
    unsigned widthSegments,
    unsigned heightSegments)
    : Geometry(BuildPlane(width, height, widthSegments, heightSegments)) {
}

/**
 * @brief Create an indexed rectilinear grid in the local XY plane.
 * @param width Full width along X.
 * @param height Full height along Y.
 * @param widthSegments Horizontal cell count.
 * @param heightSegments Vertical cell count.
 * @return Shareable triangle geometry.
 */
std::shared_ptr<const Geometry>
Geometry::Plane(float width, float height, unsigned widthSegments, unsigned heightSegments) {
    return std::make_shared<const PlaneGeometry>(width, height, widthSegments, heightSegments);
}

/**
 * @brief Build an indexed box with independently tessellated faces.
 * @param width Full extent along X.
 * @param height Full extent along Y.
 * @param depth Full extent along Z.
 * @param widthSegments Number of subdivisions along X.
 * @param heightSegments Number of subdivisions along Y.
 * @param depthSegments Number of subdivisions along Z.
 */
BoxGeometry::BoxGeometry(
    float    width,
    float    height,
    float    depth,
    unsigned widthSegments,
    unsigned heightSegments,
    unsigned depthSegments)
    : Geometry(BuildBox(width, height, depth, widthSegments, heightSegments, depthSegments)) {
}

/**
 * @brief Build an indexed box with independently tessellated faces.
 * @param width Full extent along X.
 * @param height Full extent along Y.
 * @param depth Full extent along Z.
 * @param widthSegments Number of subdivisions along X.
 * @param heightSegments Number of subdivisions along Y.
 * @param depthSegments Number of subdivisions along Z.
 * @return Six grouped faces in +X, -X, +Y, -Y, +Z, -Z material order.
 */
std::shared_ptr<const Geometry> Geometry::Box(
    float    width,
    float    height,
    float    depth,
    unsigned widthSegments,
    unsigned heightSegments,
    unsigned depthSegments) {
    return std::make_shared<const BoxGeometry>(
        width, height, depth, widthSegments, heightSegments, depthSegments);
}

/**
 * @brief Build an axis-aligned box with independent UVs for each face.
 * @param width Width of the affected image or rendering region.
 * @param depth Depth attachment or depth data consumed by the operation.
 * @param height Box height in local units.
 */
BoxGeometry::BoxGeometry(float width, float height, float depth)
    : Geometry(BuildBox(width, height, depth)) {
}

/**
 * @brief Build an axis-aligned box with independent UVs for each face.
 * @param width Width of the affected image or rendering region.
 * @param depth Depth attachment or depth data consumed by the operation.
 * @param height Box height in local units.
 * @return Owned geometry for a box with the requested dimensions.
 */
std::shared_ptr<const Geometry> Geometry::Box(float width, float height, float depth) {
    return std::make_shared<const BoxGeometry>(width, height, depth);
}

/**
 * @brief Create an indexed rectangle in the XY plane with +Z-facing winding.
 * @param width Full extent along X in local units.
 * @param height Full extent along Y in local units.
 */
PlaneGeometry::PlaneGeometry(float width, float height) : Geometry(BuildPlane(width, height)) {
}

/**
 * @brief Create an indexed rectangle in the XY plane with +Z-facing winding.
 * @param width Full extent along X in local units.
 * @param height Full extent along Y in local units.
 * @return Two counterclockwise triangles with top-down UVs.
 */
std::shared_ptr<const Geometry> Geometry::Plane(float width, float height) {
    return std::make_shared<const PlaneGeometry>(width, height);
}

}  // namespace XOS::Nerion
