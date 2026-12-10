/**
 * @file
 * @brief Intersects a layer plane on canonical mesh edges and walks the resulting loops.
 */

#include "slice-contours.h"

#include <cmath>
#include <limits>
#include <unordered_map>

namespace XOS::PrinterSlicer::Detail {

namespace {

/**
 * @brief Maps a shared mesh edge to its neighbor section vertices and intersection.
 */
struct SectionVertex {
    /**
     * @brief The intersection in input XY.
     */
    glm::dvec2 point_{0.0};
    /**
     * @brief Adjacent shared edges through the two incident triangles.
     */
    std::array<std::uint32_t, 2> neighbors_{};
    /**
     * @brief Number of incident segments found while visiting the mesh.
     */
    std::size_t degree_ = 0;
    /**
     * @brief Whether the contour walker has already emitted this point.
     */
    bool visited_ = false;
    /**
     * @brief Source surface of both triangles incident to this crossing edge.
     */
    std::uint32_t shell_ = 0;
};

/**
 * @brief Interpolates the same section point from either triangle of a shared edge.
 * @param mesh Welded mesh.
 * @param edgeIndex Crossing edge identifier.
 * @param z Section plane height in millimeters.
 * @return Intersection in input XY coordinates.
 */
glm::dvec2 Intersect(const MeshIndex& mesh, std::uint32_t edgeIndex, double z) {
    const auto&  edge = mesh.edges_[edgeIndex];
    const auto&  a    = mesh.vertices_[edge[0]];
    const auto&  b    = mesh.vertices_[edge[1]];
    const double t    = (z - a.z) / (b.z - a.z);
    return {std::lerp(a.x, b.x, t) + mesh.origin_.x, std::lerp(a.y, b.y, t) + mesh.origin_.y};
}

}

/**
 * @brief Builds section cycles using topology, without spatial endpoint snapping.
 * @param mesh Indexed mesh and its canonical edges.
 * @param stop Cooperative cancellation.
 * @param layer Section plane and contour destination.
 * @return Failure or NONE.
 * @throws std::bad_alloc If the section graph cannot be allocated.
 */
SliceError SliceContours(const MeshIndex& mesh, std::stop_token stop, Layer& layer) {
    // Insertion order makes cycle visitation independent of hash bucket or worker order.
    std::unordered_map<std::uint32_t, SectionVertex> vertices;
    std::vector<std::uint32_t>                       order;
    const double                                     z       = layer.sample_z_;
    bool                                             invalid = false;
    VisitFaces(mesh, z, z, [&](const IndexedFace& face) {
        if (invalid || stop.stop_requested()) {
            return;
        }

        // A strict section of a triangle has two distinct crossing edges.
        std::array<std::uint32_t, 2> crossings{};
        std::size_t                  count = 0;
        for (const auto edgeIndex : face.edges_) {
            const auto& edge = mesh.edges_[edgeIndex];
            if ((mesh.vertices_[edge[0]].z < z) != (mesh.vertices_[edge[1]].z < z)) {
                if (count == crossings.size()) {
                    invalid = true;
                    return;
                }
                crossings[count++] = edgeIndex;
            }
        }
        if (count != crossings.size()) {
            invalid = true;
            return;
        }
        for (std::size_t i = 0; i < crossings.size(); ++i) {
            const auto [entry, inserted] = vertices.try_emplace(crossings[i]);
            auto& vertex                 = entry->second;
            if (inserted) {
                vertex.shell_ = face.shell_;
                vertex.point_ = Intersect(mesh, crossings[i], z);
                order.push_back(crossings[i]);
            }
            if (vertex.degree_ == 2) {
                invalid = true;
                return;
            }
            vertex.neighbors_[vertex.degree_++] = crossings[1 - i];
        }
    });
    if (stop.stop_requested()) {
        return {ErrorCode::CANCELLED, "Cancelled during plane intersection."};
    }
    if (invalid) {
        return {ErrorCode::INVALID_CONTOUR, "Inconsistent intersection graph."};
    }

    for (const auto seed : order) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled during contour reconstruction."};
        }
        if (vertices.at(seed).visited_) {
            continue;
        }

        auto& contour  = layer.contours_.emplace_back();
        contour.shell_ = vertices.at(seed).shell_;
        auto& ring     = contour.points_;
        auto  previous = std::numeric_limits<std::uint32_t>::max();
        auto  current  = seed;
        do {
            auto& vertex = vertices.at(current);
            if (vertex.degree_ != 2 || vertex.visited_) {
                return {ErrorCode::INVALID_CONTOUR, "Section edges do not form closed rings."};
            }
            vertex.visited_ = true;
            ring.push_back(vertex.point_);
            const auto next = vertex.neighbors_[vertex.neighbors_[0] == previous ? 1 : 0];
            previous        = current;
            current         = next;
        } while (current != seed);
    }
    return {};
}

}
