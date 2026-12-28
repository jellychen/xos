/**
 * @file tile.h
 * @brief Evaluate dirty pages directly on a consumer's local vertex buffers.
 */

#ifndef TS_SCULPTER_GEO_TILE_H
#define TS_SCULPTER_GEO_TILE_H

#include "sculpter/spatial/tiles.h"
#include "geometry.h"
#include "surface/algorithms/normals.h"
#include "tessellation/quad-split.h"
#include <cmath>

namespace XOS::TS::Sculpter {
namespace Detail {
/**
 * @brief Normalize a face or vertex sum in double precision for large model offsets.
 * @param value Unnormalized area vector or sum of unit directions.
 * @param fallback Direction for an empty or singular sum.
 * @return A finite direction for the display buffer.
 */
inline glm::dvec3 TileUnit(const glm::dvec3& value, const glm::dvec3& fallback) {
    const double length2 = glm::dot(value, value);
    return length2 > 0. && std::isfinite(length2) ? value / std::sqrt(length2) : fallback;
}

/**
 * @brief Gather a shared vertex's entire fan in canonical order across tile copies.
 * @param mesh Immutable sculpt frame.
 * @param vertex Global vertex shared by one or more tiles.
 * @return Sum of incident unit polygon normals.
 */
inline glm::dvec3 TileSeamSum(const Surface::Mesh& mesh, Surface::Vertex vertex) {
    glm::dvec3 sum(0.);
    for (auto face : mesh.Faces(vertex)) {
        const auto n = Surface::LocalFaceNormal(mesh, face);
        sum += glm::dvec3(n[0], n[1], n[2]);
    }
    return sum;
}

/** @brief Sum the complete incident polygon normals on a native Soup page boundary. */
inline glm::dvec3 TileSeamSum(const SculptMesh& mesh, Surface::Vertex vertex) {
    glm::dvec3 sum(0.);
    for (auto face : mesh.Faces(vertex)) {
        const auto ring = mesh.Vertices(face);
        const auto ac   = Position(mesh, ring[2]) - Position(mesh, ring[0]);
        const auto bd   = Position(mesh, ring[ring.size() == 4 ? 3 : 0]) - Position(mesh, ring[1]);
        sum += TileUnit(glm::cross(ac, bd), glm::dvec3(0.));
    }
    return sum;
}

}

/**
 * @brief Reduce unit polygon normals locally and gather full fans only on shared rims.
 * @param mesh Snapshot providing all cross-page positions.
 * @param layout Stable connectivity.
 * @param index One independently writable page.
 * @param triangles Original local index stream before splitting quads.
 * @param point Return a double precision position for a local slot.
 * @param write Store the normalized direction for a local slot.
 */
template <class Read, class Write>
void TileNormals(
    const auto&               mesh,
    const TileIndex&          layout,
    size_t                    index,
    std::span<const uint32_t> triangles,
    const Read&               point,
    const Write&              write) {
    const auto&             quads = layout.quads_[index];
    std::vector<glm::dvec3> sums(layout.sources_[index].size(), glm::dvec3(0.));
    size_t                  quad = 0;
    for (size_t i = 0; i < triangles.size();) {
        const auto* ring = triangles.data() + i;
        const bool  four = quad < quads.size() && quads[quad] == i;
        const auto  ac   = point(ring[2]) - point(ring[0]);
        const auto  bd   = point(ring[four ? 3 : 0]) - point(ring[1]);
        const auto  n    = Detail::TileUnit(glm::cross(ac, bd), glm::dvec3(0.));
        sums[ring[0]] += n;
        sums[ring[1]] += n;
        sums[ring[2]] += n;
        if (four) {
            sums[ring[3]] += n;
            ++quad;
        }
        i += four ? 6 : 3;
    }

    /*
     * A local reduction omits faces owned by neighboring tiles. Revisit only the
     * shared rim so every copy gets identical shading, even after a partial redraw.
     */
    for (auto local : layout.seams_[index]) {
        sums[local] = Detail::TileSeamSum(mesh, Surface::Vertex(layout.sources_[index][local]));
    }
    for (size_t i = 0; i < sums.size(); ++i) {
        const auto n = Detail::TileUnit(sums[i], {0., 0., 1.});
        write(i, glm::vec3(n));
    }
}

/**
 * @brief Re-evaluate quad diagonals for the current positions.
 * @param layout Original rings for a page containing quads.
 * @param index Page to triangulate.
 * @param point Current local position reader.
 * @return Local triangle indices for this revision.
 */
template <class Read>
[[nodiscard]] std::vector<uint32_t>
TileTriangles(const TileIndex& layout, size_t index, const Read& point) {
    /*
     * Follow the same diagonal selection as the export tessellator. A sculpt
     * can change which diagonal lies inside a quad without changing its ring.
     */
    auto indices = layout.indices_[index];
    for (auto start : layout.quads_[index]) {
        auto*      ring = indices.data() + start;
        const auto read = [&](size_t i) { return glm::vec3(point(ring[i])); };
        const bool ac   = TS::Detail::DirectDiagonal(read(0), read(1), read(2), read(3));
        ring[2]         = ac ? ring[2] : ring[3];
        ring[3]         = ac ? ring[0] : ring[1];
    }
    return indices;
}
}

#endif
